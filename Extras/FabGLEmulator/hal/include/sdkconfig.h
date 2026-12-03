// FabGL Emulator - sdkconfig for the macOS host build
// Mirrors the baseline of the examples (sdkconfig.defaults): classic ESP32, PSRAM, 1000 Hz tick.
#pragma once

#define CONFIG_IDF_TARGET                           "esp32"
#define CONFIG_IDF_TARGET_ESP32                     1
#define CONFIG_IDF_FIRMWARE_CHIP_ID                 0x0000
#define CONFIG_FREERTOS_HZ                          1000
#define CONFIG_FREERTOS_NUMBER_OF_CORES             2
#define CONFIG_ESP_MAIN_TASK_STACK_SIZE             8192
#define CONFIG_ESP_MAIN_TASK_AFFINITY_CPU1          1
#define CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ             240
#define CONFIG_ESP32_DEFAULT_CPU_FREQ_MHZ           240
#define CONFIG_SPIRAM                               1
#define CONFIG_SPIRAM_USE_MALLOC                    1
#define CONFIG_SPIRAM_USE_MEMMAP                    1
#define CONFIG_SPIRAM_SIZE                          4194304
#define CONFIG_ESP_TASK_WDT_TIMEOUT_S               5
#define CONFIG_LOG_DEFAULT_LEVEL                    3
#define CONFIG_LOG_MAXIMUM_LEVEL                    3
#define CONFIG_FATFS_MAX_LFN                        255
#define CONFIG_FATFS_LFN_HEAP                       1
#define CONFIG_ULP_COPROC_ENABLED                   1
#define CONFIG_ULP_COPROC_TYPE_FSM                  1
#define CONFIG_ULP_COPROC_RESERVE_MEM               4096
#define CONFIG_LWIP_TCPIP_TASK_AFFINITY_CPU0        1
#define CONFIG_MBEDTLS_CUSTOM_MEM_ALLOC             1
#define CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN           16384
#define CONFIG_MBEDTLS_SSL_OUT_CONTENT_LEN          4096
#define CONFIG_ESP_WIFI_STATIC_RX_BUFFER_NUM        4
#define CONFIG_ESP_WIFI_DYNAMIC_RX_BUFFER_NUM       16
#define CONFIG_ESP_WIFI_DYNAMIC_TX_BUFFER_NUM       16
#define CONFIG_ESP_CONSOLE_UART_NUM                 0
#define CONFIG_ESP_CONSOLE_UART_BAUDRATE            115200
#define CONFIG_PARTITION_TABLE_CUSTOM               1

// Bluetooth is not emulated: BLEMIDI compiles its stubs
#undef CONFIG_BT_ENABLED
#undef CONFIG_BT_NIMBLE_ENABLED
