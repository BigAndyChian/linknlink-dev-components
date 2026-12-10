#include "emotion_radar_spi.h"

#if EMOTION_RADAR_ENABLE_SPI_POINT_CLOUD

#include <cstring>

#include <driver/gpio.h>
#include <driver/spi_slave.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

#include "board_pins.h"
#include "emotion_radar_protocol.h"

namespace {

constexpr char kTag[] = "emotion_radar_spi";
constexpr spi_host_device_t kSpiHost = SPI2_HOST;
constexpr size_t kSpiChunkSize = 10240;
constexpr size_t kSpiQueueDepth = 3;
constexpr size_t kSpiStreamSize = 32768;
constexpr size_t kSpiFrameMaxLen = 2048;
constexpr size_t kSpiParseQueueDepth = 8;
constexpr uint32_t kSpiStallTimeoutMs = 10000;
constexpr uint32_t kSpiReopenIntervalMs = 60000;

static_assert(sizeof(emotion_radar_point_t) == 20,
              "Andar 0x0A08 point layout must be 20 bytes");

struct SpiPacket {
    uint8_t *data;
    size_t len;
};

TaskHandle_t s_rx_task = nullptr;
TaskHandle_t s_parse_task = nullptr;
QueueHandle_t s_parse_queue = nullptr;
emotion_radar_spi_reopen_fn_t s_reopen_fn = nullptr;

portMUX_TYPE s_cb_lock = portMUX_INITIALIZER_UNLOCKED;
emotion_radar_point_cloud_cb_t s_callback = nullptr;
void *s_callback_ctx = nullptr;

uint8_t *alloc_stream_buffer(size_t size)
{
    auto *buf = static_cast<uint8_t *>(
        heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (buf == nullptr) {
        buf = static_cast<uint8_t *>(heap_caps_malloc(size, MALLOC_CAP_8BIT));
    }
    return buf;
}

void free_packet(SpiPacket *packet)
{
    if (packet != nullptr && packet->data != nullptr) {
        heap_caps_free(packet->data);
        packet->data = nullptr;
        packet->len = 0;
    }
}

void enqueue_packet(const uint8_t *chunk, size_t len)
{
    if (s_parse_queue == nullptr || chunk == nullptr || len == 0) {
        return;
    }
    SpiPacket packet = {
        .data = alloc_stream_buffer(len),
        .len = len,
    };
    if (packet.data == nullptr) {
        return;
    }
    std::memcpy(packet.data, chunk, len);
    if (xQueueSend(s_parse_queue, &packet, 0) != pdTRUE) {
        SpiPacket dropped = {};
        if (xQueueReceive(s_parse_queue, &dropped, 0) == pdTRUE) {
            free_packet(&dropped);
        }
        if (xQueueSend(s_parse_queue, &packet, 0) != pdTRUE) {
            free_packet(&packet);
        }
    }
}

bool init_spi_slave()
{
    gpio_config_t p29 = {};
    p29.pin_bit_mask = 1ULL << BOARD_PIN_RADAR_SPI_P29;
    p29.mode = GPIO_MODE_INPUT;
    p29.pull_up_en = GPIO_PULLUP_DISABLE;
    p29.pull_down_en = GPIO_PULLDOWN_DISABLE;
    p29.intr_type = GPIO_INTR_DISABLE;
    (void)gpio_config(&p29);

    spi_bus_config_t bus_config = {};
    bus_config.mosi_io_num = BOARD_PIN_RADAR_SPI_MOSI;
    bus_config.miso_io_num = -1;
    bus_config.sclk_io_num = BOARD_PIN_RADAR_SPI_CLK;
    bus_config.quadwp_io_num = -1;
    bus_config.quadhd_io_num = -1;
    bus_config.max_transfer_sz = static_cast<int>(kSpiChunkSize);

    spi_slave_interface_config_t slave_config = {};
    slave_config.mode = 0;
    slave_config.spics_io_num = BOARD_PIN_RADAR_SPI_CS;
    slave_config.queue_size = static_cast<int>(kSpiQueueDepth);

    const esp_err_t err = spi_slave_initialize(kSpiHost, &bus_config, &slave_config,
                                               SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "spi_slave_initialize failed: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

bool queue_all_transactions(uint8_t *chunks[kSpiQueueDepth],
                            spi_slave_transaction_t descs[kSpiQueueDepth])
{
    for (size_t i = 0; i < kSpiQueueDepth; ++i) {
        std::memset(chunks[i], 0, kSpiChunkSize);
        std::memset(&descs[i], 0, sizeof(descs[i]));
        descs[i].length = kSpiChunkSize * 8;
        descs[i].tx_buffer = nullptr;
        descs[i].rx_buffer = chunks[i];
        const esp_err_t err = spi_slave_queue_trans(kSpiHost, &descs[i], pdMS_TO_TICKS(1000));
        if (err != ESP_OK) {
            ESP_LOGW(kTag, "spi_slave_queue_trans[%u] failed: %s",
                     static_cast<unsigned>(i), esp_err_to_name(err));
            return false;
        }
    }
    return true;
}

bool parse_stream_frame(uint8_t *stream, size_t *stream_len,
                        uint8_t *frame_data, uint16_t *frame_id,
                        uint16_t *frame_type, uint16_t *frame_size)
{
    using namespace emotion_radar_proto;
    size_t offset = 0;
    while (*stream_len - offset >= sizeof(wire_header_t)) {
        const uint8_t *hdr = stream + offset;
        if (hdr[0] != 0x01 || checksum(hdr, sizeof(wire_header_t) - 1) != hdr[7]) {
            ++offset;
            continue;
        }
        const uint16_t id = read_be16(hdr + 1);
        const uint16_t len = read_be16(hdr + 3);
        const uint16_t type = read_be16(hdr + 5);
        if (len > kSpiFrameMaxLen) {
            ++offset;
            continue;
        }
        const size_t total_len = sizeof(wire_header_t) + len + (len > 0 ? 1U : 0U);
        if (*stream_len - offset < total_len) {
            break;
        }
        const uint8_t *payload = hdr + sizeof(wire_header_t);
        if (len > 0 && checksum(payload, len) != payload[len]) {
            ++offset;
            continue;
        }
        if (len > 0) {
            std::memcpy(frame_data, payload, len);
        }
        *frame_id = id;
        *frame_type = type;
        *frame_size = len;
        offset += total_len;
        if (offset < *stream_len) {
            std::memmove(stream, stream + offset, *stream_len - offset);
        }
        *stream_len -= offset;
        return true;
    }
    if (offset > 0) {
        if (offset < *stream_len) {
            std::memmove(stream, stream + offset, *stream_len - offset);
        }
        *stream_len -= offset;
    }
    if (*stream_len > kSpiStreamSize - kSpiChunkSize) {
        std::memmove(stream, stream + (*stream_len - 16), 16);
        *stream_len = 16;
    }
    return false;
}

void dispatch_point_cloud(const uint8_t *payload, size_t payload_len, uint16_t frame_id)
{
    if (payload_len < sizeof(int32_t)) {
        return;
    }
    emotion_radar_point_cloud_cb_t cb = nullptr;
    void *ctx = nullptr;
    portENTER_CRITICAL(&s_cb_lock);
    cb = s_callback;
    ctx = s_callback_ctx;
    portEXIT_CRITICAL(&s_cb_lock);
    if (cb == nullptr) {
        return;
    }

    int32_t raw_count = 0;
    std::memcpy(&raw_count, payload, sizeof(raw_count));
    const size_t max_points = (payload_len - sizeof(int32_t)) / sizeof(emotion_radar_point_t);
    size_t count = raw_count > 0 ? static_cast<size_t>(raw_count) : 0;
    if (count > max_points) {
        count = max_points;
    }
    const auto *points = reinterpret_cast<const emotion_radar_point_t *>(
        payload + sizeof(int32_t));
    cb(points, count, frame_id, ctx);
}

void spi_parse_task(void *)
{
    auto *frame_data = static_cast<uint8_t *>(
        heap_caps_malloc(kSpiFrameMaxLen, MALLOC_CAP_8BIT));
    uint8_t *stream = alloc_stream_buffer(kSpiStreamSize);
    if (frame_data == nullptr || stream == nullptr) {
        heap_caps_free(frame_data);
        heap_caps_free(stream);
        ESP_LOGE(kTag, "point-cloud parser buffer allocation failed");
        s_parse_task = nullptr;
        vTaskDelete(nullptr);
        return;
    }

    size_t stream_len = 0;
    SpiPacket packet = {};
    while (true) {
        if (xQueueReceive(s_parse_queue, &packet, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        if (packet.data != nullptr && packet.len > 0) {
            if (stream_len + packet.len > kSpiStreamSize) {
                if (stream_len >= 16) {
                    std::memmove(stream, stream + (stream_len - 16), 16);
                    stream_len = 16;
                } else {
                    stream_len = 0;
                }
            }
            std::memcpy(stream + stream_len, packet.data, packet.len);
            stream_len += packet.len;
        }
        free_packet(&packet);

        uint16_t frame_id = 0;
        uint16_t frame_type = 0;
        uint16_t frame_size = 0;
        while (parse_stream_frame(stream, &stream_len, frame_data,
                                  &frame_id, &frame_type, &frame_size)) {
            if (frame_type == emotion_radar_proto::kPointCloudFrame) {
                dispatch_point_cloud(frame_data, frame_size, frame_id);
            }
        }
    }
}

void spi_rx_task(void *)
{
    uint8_t *chunks[kSpiQueueDepth] = {};
    spi_slave_transaction_t descs[kSpiQueueDepth] = {};
    for (size_t i = 0; i < kSpiQueueDepth; ++i) {
        chunks[i] = static_cast<uint8_t *>(heap_caps_malloc(kSpiChunkSize, MALLOC_CAP_DMA));
        if (chunks[i] == nullptr) {
            ESP_LOGE(kTag, "SPI DMA buffer allocation failed");
            for (size_t j = 0; j < i; ++j) {
                heap_caps_free(chunks[j]);
            }
            s_rx_task = nullptr;
            vTaskDelete(nullptr);
            return;
        }
    }

    if (!init_spi_slave()) {
        for (size_t i = 0; i < kSpiQueueDepth; ++i) {
            heap_caps_free(chunks[i]);
        }
        s_rx_task = nullptr;
        vTaskDelete(nullptr);
        return;
    }

    (void)queue_all_transactions(chunks, descs);
    ESP_LOGI(kTag, "radar SPI slave ready: MOSI=%d CLK=%d MISO=%d CS=%d P29=%d",
             BOARD_PIN_RADAR_SPI_MOSI, BOARD_PIN_RADAR_SPI_CLK,
             BOARD_PIN_RADAR_SPI_MISO, BOARD_PIN_RADAR_SPI_CS,
             BOARD_PIN_RADAR_SPI_P29);

    TickType_t last_trans_tick = xTaskGetTickCount();
    TickType_t last_recover_tick = last_trans_tick;
    TickType_t last_reopen_tick = last_trans_tick;

    while (true) {
        const TickType_t now = xTaskGetTickCount();
        if (now - last_trans_tick > pdMS_TO_TICKS(kSpiStallTimeoutMs) &&
            now - last_recover_tick > pdMS_TO_TICKS(kSpiStallTimeoutMs)) {
            last_recover_tick = now;
            (void)spi_slave_free(kSpiHost);
            vTaskDelay(pdMS_TO_TICKS(50));
            if (init_spi_slave() && queue_all_transactions(chunks, descs)) {
                last_trans_tick = xTaskGetTickCount();
                if (s_reopen_fn != nullptr) {
                    (void)s_reopen_fn();
                }
            }
            continue;
        }

        if (now - last_reopen_tick > pdMS_TO_TICKS(kSpiReopenIntervalMs)) {
            last_reopen_tick = now;
            if (s_reopen_fn != nullptr) {
                (void)s_reopen_fn();
            }
        }

        spi_slave_transaction_t *trans = nullptr;
        const esp_err_t err = spi_slave_get_trans_result(kSpiHost, &trans, pdMS_TO_TICKS(100));
        if (err == ESP_ERR_TIMEOUT) {
            continue;
        }
        if (err != ESP_OK || trans == nullptr) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        last_trans_tick = xTaskGetTickCount();
        size_t trans_bytes = (trans->trans_len + 7U) / 8U;
        if (trans_bytes > kSpiChunkSize) {
            trans_bytes = kSpiChunkSize;
        }
        if (trans_bytes > 0) {
            enqueue_packet(static_cast<const uint8_t *>(trans->rx_buffer), trans_bytes);
        }
        if (spi_slave_queue_trans(kSpiHost, trans, pdMS_TO_TICKS(100)) != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }
}

}  // namespace

esp_err_t emotion_radar_spi_start(emotion_radar_spi_reopen_fn_t reopen_fn)
{
    s_reopen_fn = reopen_fn;
    if (s_parse_queue == nullptr) {
        s_parse_queue = xQueueCreate(kSpiParseQueueDepth, sizeof(SpiPacket));
        if (s_parse_queue == nullptr) {
            return ESP_ERR_NO_MEM;
        }
    }
    if (s_parse_task == nullptr) {
        if (xTaskCreate(spi_parse_task, "radar_spi_parse", 4096, nullptr, 2,
                        &s_parse_task) != pdPASS) {
            s_parse_task = nullptr;
            return ESP_ERR_NO_MEM;
        }
    }
    if (s_rx_task == nullptr) {
        if (xTaskCreate(spi_rx_task, "radar_spi_rx", 4096, nullptr, 3,
                        &s_rx_task) != pdPASS) {
            s_rx_task = nullptr;
            return ESP_ERR_NO_MEM;
        }
    }
    return ESP_OK;
}

esp_err_t emotion_radar_spi_register_callback(emotion_radar_point_cloud_cb_t cb,
                                              void *user_ctx)
{
    portENTER_CRITICAL(&s_cb_lock);
    s_callback = cb;
    s_callback_ctx = user_ctx;
    portEXIT_CRITICAL(&s_cb_lock);
    return ESP_OK;
}

#else  // !EMOTION_RADAR_ENABLE_SPI_POINT_CLOUD

esp_err_t emotion_radar_spi_start(emotion_radar_spi_reopen_fn_t)
{
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t emotion_radar_spi_register_callback(emotion_radar_point_cloud_cb_t, void *)
{
    return ESP_ERR_NOT_SUPPORTED;
}

#endif
