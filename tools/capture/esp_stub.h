#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_NVS_NOT_FOUND 0x1102
#define ESP_ERROR_CHECK(x) (void)(x)
#define IRAM_ATTR
#define DRAM_ATTR
#define EXT_RAM_BSS_ATTR
#define RTC_NOINIT_ATTR
#define RTC_DATA_ATTR
#define EXT_RAM_NOINIT_ATTR
#define IRAM_ATTR
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_INTERNAL 2
#define MALLOC_CAP_8BIT 4
#define MALLOC_CAP_DMA 8
#define MALLOC_CAP_DEFAULT 16
#define heap_caps_malloc(s,c) malloc(s)
#define heap_caps_calloc(n,s,c) calloc(n,s)
#define heap_caps_realloc(p,s,c) realloc(p,s)
#define heap_caps_aligned_alloc(a,s,c) aligned_alloc(a,((s)+(a)-1)/(a)*(a))
#define heap_caps_free(p) free(p)
#define heap_caps_get_free_size(c) (4u<<20)
#define heap_caps_get_largest_free_block(c) (1u<<20)
#define heap_caps_get_minimum_free_size(c) (1u<<20)
#define ESP_LOGE(t, ...) ((void)0)
#define ESP_LOGW(t, ...) ((void)0)
#define ESP_LOGI(t, ...) ((void)0)
#define ESP_LOGD(t, ...) ((void)0)
#define ESP_LOGV(t, ...) ((void)0)
#define ESP_EARLY_LOGI(t, ...) ((void)0)
#define ESP_EARLY_LOGW(t, ...) ((void)0)
int64_t esp_timer_get_time(void);
typedef void *esp_timer_handle_t;
typedef struct { void (*callback)(void*); void *arg; int dispatch_method; const char *name; bool skip_unhandled_events; } esp_timer_create_args_t;
esp_err_t esp_timer_create(const esp_timer_create_args_t*, esp_timer_handle_t*);
esp_err_t esp_timer_start_once(esp_timer_handle_t, uint64_t);
esp_err_t esp_timer_start_periodic(esp_timer_handle_t, uint64_t);
esp_err_t esp_timer_stop(esp_timer_handle_t);
esp_err_t esp_timer_delete(esp_timer_handle_t);
bool esp_timer_is_active(esp_timer_handle_t);
/* FreeRTOS */
typedef uint32_t TickType_t;
typedef int BaseType_t;
typedef unsigned UBaseType_t;
typedef void *TaskHandle_t, *SemaphoreHandle_t, *QueueHandle_t, *EventGroupHandle_t, *TimerHandle_t;
typedef uint32_t EventBits_t;
typedef struct { int dummy[32]; } StaticSemaphore_t, StaticQueue_t, StaticTask_t;
typedef uint8_t StackType_t;
#define portMAX_DELAY 0xffffffffu
#define pdMS_TO_TICKS(x) (x)
#define portTICK_PERIOD_MS 1
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define tskNO_AFFINITY -1
#define portMUX_INITIALIZER_UNLOCKED {0}
typedef struct { int x; } portMUX_TYPE;
#define portENTER_CRITICAL(m) ((void)0)
#define portEXIT_CRITICAL(m) ((void)0)
#define taskENTER_CRITICAL(m) ((void)0)
#define taskEXIT_CRITICAL(m) ((void)0)
#define xSemaphoreTake(s,t) 1
#define xSemaphoreGive(s) 1
#define xSemaphoreTakeRecursive(s,t) 1
#define xSemaphoreGiveRecursive(s) 1
#define xSemaphoreCreateMutex() ((void*)1)
#define xSemaphoreCreateRecursiveMutex() ((void*)1)
#define xSemaphoreCreateBinary() ((void*)1)
#define xSemaphoreCreateMutexStatic(b) ((void*)1)
#define xSemaphoreCreateBinaryStatic(b) ((void*)1)
#define vSemaphoreDelete(s) ((void)0)
#define vTaskDelay(t) ((void)0)
TickType_t xTaskGetTickCount(void);
TaskHandle_t xTaskGetCurrentTaskHandle(void);
#define configTICK_RATE_HZ 1000
/* NVS */
typedef uint32_t nvs_handle_t;
typedef int nvs_open_mode_t;
#define NVS_READONLY 0
#define NVS_READWRITE 1
/* gpio */
typedef int gpio_num_t;
#define GPIO_NUM_NC -1
/* misc */
typedef struct { char version[32]; char project_name[32]; char time[16]; char date[16]; char idf_ver[32]; uint8_t app_elf_sha256[32]; } esp_app_desc_t;
const esp_app_desc_t *esp_app_get_description(void);
typedef struct { int type, subtype; uint32_t address, size; char label[17]; } esp_partition_t;
#define ESP_IDF_VERSION_MAJOR 5
#define ESP_IDF_VERSION_MINOR 5
#define ESP_IDF_VERSION_PATCH 6
#define ESP_IDF_VERSION_VAL(a,b,c) (((a)<<16)|((b)<<8)|(c))
#define ESP_IDF_VERSION ESP_IDF_VERSION_VAL(5,5,6)
const char *esp_get_idf_version(void);
const char *esp_err_to_name(esp_err_t);
void esp_restart(void);
uint32_t esp_random(void);
typedef enum { ESP_RST_UNKNOWN, ESP_RST_POWERON, ESP_RST_EXT, ESP_RST_SW, ESP_RST_PANIC, ESP_RST_INT_WDT, ESP_RST_TASK_WDT, ESP_RST_WDT, ESP_RST_DEEPSLEEP, ESP_RST_BROWNOUT, ESP_RST_SDIO } esp_reset_reason_t;
esp_reset_reason_t esp_reset_reason(void);
typedef struct httpd_req httpd_req_t; typedef int httpd_handle_t;
typedef void (*TaskFunction_t)(void*);
#define ESP_ERR_NOT_SUPPORTED 0x106
typedef void *i2c_master_dev_handle_t, *i2c_master_bus_handle_t;
