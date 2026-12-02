
/**
 * @file mqtt_lab.c
 * @brief Laboratorio de MQTT y MQTTS con ESP-IDF.
 *
 * Tareas del laboratorio:
 *
 * TASK 1: Gestionar eventos MQTT, suscripciones y mensajes.
 * TASK 2: Iniciar cliente MQTT sin cifrado y configurar LWT.
 * TASK 3: Publicar telemetria en formato JSON.
 * TASK 4: Procesar comandos remotos mediante JSON.
 * TASK 5: Implementar MQTT seguro utilizando TLS.
 *
 * Los comandos y campos JSON permanecen en ingles para
 * mantener compatibilidad con el protocolo del laboratorio.
 */

#include "mqtt_lab.h"
#include "lab_credentials.h"
#include "lab_certificates.h"
#include "wifi_sta.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_system.h"
#include "mqtt_client.h"
#include "cJSON.h"

static const char *TAG = "MQTT_LAB";

/* ============================================================
 * VARIABLES GLOBALES
 * ============================================================ */

static esp_mqtt_client_handle_t s_mqtt_client = NULL;
static bool s_is_connected = false;

static uint32_t s_telemetry_interval_sec = 10;

/* Temas MQTT asociados a la direccion MAC del ESP32 */

static char s_mac_clean[13]       = {0};
static char s_topic_telemetry[64] = {0};
static char s_topic_cmd[64]       = {0};
static char s_topic_status[64]    = {0};

/* Declaracion anticipada de la funcion de comandos */

static void mqtt_process_incoming_command(
    const char *topic,
    const char *payload
);


/* ============================================================
 * INICIALIZACION DE TEMAS MQTT
 * ============================================================ */

void mqtt_lab_init_topics(void)
{
    char mac_colon[18] = {0};

    wifi_get_mac_str(mac_colon, sizeof(mac_colon));

    /*
     * Convertir MAC:
     * 3C:DC:75:62:C5:24 -> 3CDC7562C524
     */

    int j = 0;

    for (int i = 0;
         mac_colon[i] != '\0' &&
         j < (int)sizeof(s_mac_clean) - 1;
         i++) {

        if (mac_colon[i] != ':') {
            s_mac_clean[j++] = mac_colon[i];
        }
    }

    s_mac_clean[j] = '\0';

    snprintf(
        s_topic_telemetry,
        sizeof(s_topic_telemetry),
        "%s/%s/telemetry",
        LAB_TOPIC_PREFIX,
        s_mac_clean
    );

    snprintf(
        s_topic_cmd,
        sizeof(s_topic_cmd),
        "%s/%s/cmd",
        LAB_TOPIC_PREFIX,
        s_mac_clean
    );

    snprintf(
        s_topic_status,
        sizeof(s_topic_status),
        "%s/%s/status",
        LAB_TOPIC_PREFIX,
        s_mac_clean
    );

    ESP_LOGI(TAG, "Temas MQTT del dispositivo inicializados:");

    ESP_LOGI(
        TAG,
        "  [PUB] Telemetria : %s",
        s_topic_telemetry
    );

    ESP_LOGI(
        TAG,
        "  [SUB] Comandos   : %s",
        s_topic_cmd
    );

    ESP_LOGI(
        TAG,
        "  [LWT] Estado     : %s",
        s_topic_status
    );
}


/* ============================================================
 * TASK 4: PROCESAR COMANDOS JSON Y PUBLICAR RESPUESTAS
 * ============================================================ */

static void mqtt_process_incoming_command(
    const char *topic,
    const char *payload
)
{
    ESP_LOGI(
        TAG,
        "Procesando comando del tema [%s]: %s",
        topic,
        payload
    );

    /* --- STUDENT CODE START (Task 4) --- */

    cJSON *root = cJSON_Parse(payload);

    if (root == NULL) {
        ESP_LOGE(
            TAG,
            "El comando recibido no contiene un JSON valido"
        );
        return;
    }

    cJSON *action = cJSON_GetObjectItemCaseSensitive(
        root,
        "action"
    );

    if (!cJSON_IsString(action) ||
        action->valuestring == NULL) {

        ESP_LOGE(
            TAG,
            "El comando no contiene una accion valida"
        );

        cJSON_Delete(root);
        return;
    }

    /* Comando: cambiar intervalo de telemetria */

    if (strcmp(action->valuestring, "set_interval") == 0) {

        cJSON *val = cJSON_GetObjectItemCaseSensitive(
            root,
            "value"
        );

        if (cJSON_IsNumber(val) &&
            val->valuedouble >= 1 &&
            val->valuedouble <= 60 &&
            val->valuedouble == (double)val->valueint) {

            s_telemetry_interval_sec =
                (uint32_t)val->valueint;

            ESP_LOGI(
                TAG,
                "Intervalo de telemetria actualizado a %lu segundos",
                (unsigned long)s_telemetry_interval_sec
            );

            esp_mqtt_client_publish(
                s_mqtt_client,
                s_topic_status,
                "{\"status\":\"interval_updated\"}",
                0,
                1,
                0
            );

        } else {

            ESP_LOGW(
                TAG,
                "Intervalo no valido: debe ser un entero entre 1 y 60"
            );
        }
    }

    /* Comando: verificar comunicacion */

    else if (strcmp(action->valuestring, "ping") == 0) {

        ESP_LOGI(
            TAG,
            "Comando PING recibido. Enviando respuesta PONG"
        );

        esp_mqtt_client_publish(
            s_mqtt_client,
            s_topic_status,
            "{\"status\":\"pong\"}",
            0,
            1,
            0
        );
    }

    /* Comando: reiniciar ESP32 */

    else if (strcmp(action->valuestring, "reboot") == 0) {

        ESP_LOGW(
            TAG,
            "Comando de reinicio recibido. Reiniciando ESP32"
        );

        esp_mqtt_client_publish(
            s_mqtt_client,
            s_topic_status,
            "{\"status\":\"rebooting\"}",
            0,
            1,
            0
        );

        cJSON_Delete(root);

        /*
         * El reinicio es inmediato, por lo que el mensaje
         * de estado podria no alcanzar a enviarse.
         */

        esp_restart();
        return;
    }

    /* Comando no reconocido */

    else {

        ESP_LOGW(
            TAG,
            "Comando MQTT no reconocido: %s",
            action->valuestring
        );
    }

    cJSON_Delete(root);

    /* --- STUDENT CODE END (Task 4) --- */
}


/* ============================================================
 * TASK 1: MANEJADOR DE EVENTOS MQTT
 * ============================================================ */

static void mqtt_event_handler(
    void *handler_args,
    esp_event_base_t base,
    int32_t event_id,
    void *event_data
)
{
    (void)handler_args;
    (void)base;

    esp_mqtt_event_handle_t event =
        (esp_mqtt_event_handle_t)event_data;

    esp_mqtt_client_handle_t client = event->client;

    switch ((esp_mqtt_event_id_t)event_id) {

        /* ----------------------------------------------------
         * TASK 1A: CONEXION Y SUSCRIPCION
         * ---------------------------------------------------- */

        case MQTT_EVENT_CONNECTED: {

            ESP_LOGI(
                TAG,
                "MQTT conectado correctamente al broker"
            );

            s_is_connected = true;

            /* --- STUDENT CODE START (Task 1A) --- */

            int msg_id = esp_mqtt_client_subscribe(
                client,
                s_topic_cmd,
                1
            );

            if (msg_id >= 0) {

                ESP_LOGI(
                    TAG,
                    "Suscripcion a comandos solicitada. ID: %d",
                    msg_id
                );

            } else {

                ESP_LOGE(
                    TAG,
                    "No fue posible suscribirse al tema de comandos"
                );
            }

            /* Publicar estado ONLINE con QoS 1 y retain 1 */

            msg_id = esp_mqtt_client_publish(
                client,
                s_topic_status,
                "{\"status\":\"online\"}",
                0,
                1,
                1
            );

            if (msg_id >= 0) {

                ESP_LOGI(
                    TAG,
                    "Publicacion del estado EN LINEA solicitada. ID: %d",
                    msg_id
                );

            } else {

                ESP_LOGE(
                    TAG,
                    "No fue posible publicar el estado EN LINEA"
                );
            }

            /* --- STUDENT CODE END (Task 1A) --- */

            break;
        }

        /* ----------------------------------------------------
         * DESCONEXION DEL BROKER
         * ---------------------------------------------------- */

        case MQTT_EVENT_DISCONNECTED:

            ESP_LOGW(
                TAG,
                "Se perdio la conexion con el broker MQTT"
            );

            s_is_connected = false;
            break;

        /* ----------------------------------------------------
         * SUSCRIPCION CONFIRMADA
         * ---------------------------------------------------- */

        case MQTT_EVENT_SUBSCRIBED:

            ESP_LOGI(
                TAG,
                "Suscripcion MQTT confirmada. ID: %d",
                event->msg_id
            );

            break;

        /* ----------------------------------------------------
         * PUBLICACION CONFIRMADA
         * ---------------------------------------------------- */

        case MQTT_EVENT_PUBLISHED:

            ESP_LOGD(
                TAG,
                "Publicacion MQTT confirmada. ID: %d",
                event->msg_id
            );

            break;

        /* ----------------------------------------------------
         * TASK 1B: RECEPCION SEGURA DE MENSAJES
         * ---------------------------------------------------- */

        case MQTT_EVENT_DATA: {

            ESP_LOGI(
                TAG,
                "Se recibio un mensaje MQTT"
            );

            /* --- STUDENT CODE START (Task 1B) --- */

            char topic_buf[128] = {0};
            char data_buf[512] = {0};

            /*
             * Los buffers recibidos por MQTT no incluyen
             * obligatoriamente el caracter terminador '\0'.
             *
             * Se verifican las longitudes y se rechazan
             * mensajes fragmentados o demasiado grandes.
             */

            if (event->topic_len <= 0 ||
                event->topic_len >= (int)sizeof(topic_buf) ||
                event->data_len < 0 ||
                event->data_len >= (int)sizeof(data_buf) ||
                event->current_data_offset != 0 ||
                event->total_data_len != event->data_len) {

                ESP_LOGW(
                    TAG,
                    "Mensaje MQTT invalido, demasiado grande o incompleto"
                );

                break;
            }

            memcpy(
                topic_buf,
                event->topic,
                (size_t)event->topic_len
            );

            memcpy(
                data_buf,
                event->data,
                (size_t)event->data_len
            );

            topic_buf[event->topic_len] = '\0';
            data_buf[event->data_len] = '\0';

            ESP_LOGI(
                TAG,
                "Tema recibido: %s",
                topic_buf
            );

            ESP_LOGI(
                TAG,
                "Contenido recibido: %s",
                data_buf
            );

            if (strcmp(topic_buf, s_topic_cmd) == 0) {

                mqtt_process_incoming_command(
                    topic_buf,
                    data_buf
                );

            } else {

                ESP_LOGW(
                    TAG,
                    "Mensaje ignorado: no pertenece al tema de comandos"
                );
            }

            /* --- STUDENT CODE END (Task 1B) --- */

            break;
        }

        /* ----------------------------------------------------
         * ERRORES DE COMUNICACION MQTT / TLS
         * ---------------------------------------------------- */

        case MQTT_EVENT_ERROR:

            ESP_LOGE(
                TAG,
                "Se produjo un error de comunicacion MQTT"
            );

            if (event->error_handle != NULL &&
                event->error_handle->error_type ==
                    MQTT_ERROR_TYPE_TCP_TRANSPORT) {

                ESP_LOGE(
                    TAG,
                    "Codigo esp-tls: 0x%x",
                    event->error_handle->esp_tls_last_esp_err
                );

                ESP_LOGE(
                    TAG,
                    "Error de la pila TLS: 0x%x",
                    event->error_handle->esp_tls_stack_err
                );

                ESP_LOGE(
                    TAG,
                    "Indicadores de verificacion del certificado: 0x%x",
                    event->error_handle->esp_tls_cert_verify_flags
                );
            }

            break;

        default:
            break;
    }
}


/* ============================================================
 * TASK 2: INICIAR CLIENTE MQTT SIN CIFRADO Y CONFIGURAR LWT
 * ============================================================ */

esp_err_t mqtt_app_start_plaintext(void)
{
    mqtt_lab_init_topics();

    ESP_LOGI(
        TAG,
        "Iniciando cliente MQTT sin cifrado: %s",
        LAB_MQTT_BROKER_PLAIN_URI
    );

    /* --- STUDENT CODE START (Task 2) --- */

    esp_mqtt_client_config_t mqtt_cfg = {0};

    /* Configurar direccion del broker */

    mqtt_cfg.broker.address.uri =
        LAB_MQTT_BROKER_PLAIN_URI;
        // Tiempo de mantenimiento de conexion MQTT
mqtt_cfg.session.keepalive = 10;

    /* Configurar Last Will and Testament */

    mqtt_cfg.session.last_will.topic = s_topic_status;

    mqtt_cfg.session.last_will.msg =
        "{\"status\":\"offline_unexpected\"}";

    mqtt_cfg.session.last_will.msg_len = 0;
    mqtt_cfg.session.last_will.qos = 1;
    mqtt_cfg.session.last_will.retain = 1;

    /* Inicializar cliente MQTT */

    s_mqtt_client = esp_mqtt_client_init(&mqtt_cfg);

    if (s_mqtt_client == NULL) {

        ESP_LOGE(
            TAG,
            "No fue posible inicializar el cliente MQTT"
        );

        return ESP_FAIL;
    }

    /* Registrar manejador de eventos */

    esp_err_t err = esp_mqtt_client_register_event(
        s_mqtt_client,
        ESP_EVENT_ANY_ID,
        mqtt_event_handler,
        NULL
    );

    if (err != ESP_OK) {

        ESP_LOGE(
            TAG,
            "No fue posible registrar los eventos MQTT"
        );

        esp_mqtt_client_destroy(s_mqtt_client);
        s_mqtt_client = NULL;

        return err;
    }

    /* Iniciar conexion con Mosquitto */

    err = esp_mqtt_client_start(s_mqtt_client);

    if (err != ESP_OK) {

        ESP_LOGE(
            TAG,
            "No fue posible iniciar la conexion MQTT"
        );

        esp_mqtt_client_destroy(s_mqtt_client);
        s_mqtt_client = NULL;

    } else {

        ESP_LOGI(
            TAG,
            "Cliente MQTT iniciado. Esperando conexion con el broker"
        );
    }

    return err;

    /* --- STUDENT CODE END (Task 2) --- */
}


/* ============================================================
 * TASK 3: GENERAR Y PUBLICAR TELEMETRIA JSON
 * ============================================================ */

esp_err_t mqtt_publish_telemetry(
    int rssi_dbm,
    uint32_t uptime_sec,
    uint32_t free_heap
)
{
    if (!s_is_connected || s_mqtt_client == NULL) {

        ESP_LOGW(
            TAG,
            "No se puede publicar: el cliente MQTT no esta conectado"
        );

        return ESP_FAIL;
    }

    /* --- STUDENT CODE START (Task 3) --- */

    cJSON *root = cJSON_CreateObject();

    if (root == NULL) {

        ESP_LOGE(
            TAG,
            "No fue posible crear el JSON de telemetria"
        );

        return ESP_ERR_NO_MEM;
    }

    /* Agregar los cinco campos exigidos */

    cJSON_AddStringToObject(
        root,
        "student_id",
        LAB_STUDENT_ID
    );

    cJSON_AddStringToObject(
        root,
        "mac",
        s_mac_clean
    );

    cJSON_AddNumberToObject(
        root,
        "rssi_dbm",
        rssi_dbm
    );

    cJSON_AddNumberToObject(
        root,
        "uptime_sec",
        uptime_sec
    );

    cJSON_AddNumberToObject(
        root,
        "free_heap",
        free_heap
    );

    /* Convertir el objeto JSON en texto */

    char *json_str = cJSON_PrintUnformatted(root);

    /* Liberar la estructura JSON */

    cJSON_Delete(root);

    if (json_str == NULL) {

        ESP_LOGE(
            TAG,
            "No fue posible convertir la telemetria a JSON"
        );

        return ESP_ERR_NO_MEM;
    }

    /* Publicar telemetria con QoS 1 y retain 0 */

    int msg_id = esp_mqtt_client_publish(
        s_mqtt_client,
        s_topic_telemetry,
        json_str,
        0,
        1,
        0
    );

    if (msg_id >= 0) {

        ESP_LOGI(
            TAG,
            "Telemetria enviada a la cola MQTT: %s",
            json_str
        );

    } else {

        ESP_LOGE(
            TAG,
            "No fue posible publicar los datos de telemetria"
        );
    }

    /* Liberar memoria dinamica */

    free(json_str);

    if (msg_id >= 0) {
        return ESP_OK;
    }

    return ESP_FAIL;

    /* --- STUDENT CODE END (Task 3) --- */
}


/* ============================================================
 * TASK 5: INICIAR CLIENTE MQTTS CON CERTIFICADO TLS
 * ============================================================ */

esp_err_t mqtt_app_start_tls(void)
{
    mqtt_lab_init_topics();

    ESP_LOGI(
        TAG,
        "Iniciando cliente MQTT seguro (TLS): %s",
        LAB_MQTT_BROKER_TLS_URI
    );

    /* --- STUDENT CODE START (Task 5) --- */

    esp_mqtt_client_config_t mqtt_cfg = {0};

    /* Configurar direccion del broker seguro */

    mqtt_cfg.broker.address.uri =
        LAB_MQTT_BROKER_TLS_URI;

    /* Configurar certificado de la autoridad certificadora */

    mqtt_cfg.broker.verification.certificate =
        LAB_CA_CERT_PEM;

    /* Configurar Last Will and Testament */

    mqtt_cfg.session.last_will.topic = s_topic_status;

    mqtt_cfg.session.last_will.msg =
        "{\"status\":\"offline_unexpected\"}";

    mqtt_cfg.session.last_will.msg_len = 0;
    mqtt_cfg.session.last_will.qos = 1;
    mqtt_cfg.session.last_will.retain = 1;

    /*
     * El ejercicio opcional de autenticacion mutua (mTLS)
     * requiere los certificados del cliente.
     *
     * No se activa para la prueba TLS obligatoria.
     */

    (void)LAB_CLIENT_CERT_PEM;
    (void)LAB_CLIENT_KEY_PEM;

    /* Inicializar cliente MQTTS */

    s_mqtt_client = esp_mqtt_client_init(&mqtt_cfg);

    if (s_mqtt_client == NULL) {

        ESP_LOGE(
            TAG,
            "No fue posible inicializar el cliente MQTTS"
        );

        return ESP_FAIL;
    }

    /* Registrar manejador de eventos */

    esp_err_t err = esp_mqtt_client_register_event(
        s_mqtt_client,
        ESP_EVENT_ANY_ID,
        mqtt_event_handler,
        NULL
    );

    if (err != ESP_OK) {

        ESP_LOGE(
            TAG,
            "No fue posible registrar los eventos MQTTS"
        );

        esp_mqtt_client_destroy(s_mqtt_client);
        s_mqtt_client = NULL;

        return err;
    }

    /* Iniciar conexion TLS */

    err = esp_mqtt_client_start(s_mqtt_client);

    if (err != ESP_OK) {

        ESP_LOGE(
            TAG,
            "No fue posible iniciar la conexion MQTTS"
        );

        esp_mqtt_client_destroy(s_mqtt_client);
        s_mqtt_client = NULL;

    } else {

        ESP_LOGI(
            TAG,
            "Cliente MQTTS iniciado. Esperando verificacion TLS"
        );
    }

    return err;

    /* --- STUDENT CODE END (Task 5) --- */
}


/* ============================================================
 * FUNCIONES AUXILIARES
 * ============================================================ */

bool mqtt_lab_is_connected(void)
{
    return s_is_connected;
}

uint32_t mqtt_lab_get_interval_sec(void)
{
    return s_telemetry_interval_sec;
}
