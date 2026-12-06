#ifndef DUCK_SHUTDOWN_BUS_H
#define DUCK_SHUTDOWN_BUS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "power_control.h"
#define SD_PAYLOAD_SIZE 32u
typedef enum { SD_REJECTED, SD_ACK_RECEIVED, SD_FINAL_RECEIVED, SD_DUPLICATE } sd_result;
enum { SD_KIND_ACK=1, SD_KIND_KERNEL_FINAL=2 };
typedef struct {
    uint32_t minimum_guard_ms,maximum_RX_age_ms,maximum_final_age_ms;
    bool kernel_path_qualified;
} sd_config;
typedef struct {
    sd_config cfg;
    uint32_t session,armed_at,final_received_at;
    uint8_t nonce[16];
    bool armed,final_seen;
} sd_context;
uint32_t sd_crc32c(const uint8_t *p,size_t n);
bool sd_init(sd_context *p,sd_config cfg);
/* Caller has negotiated a fresh128-bit transaction token, flushed old RX,
 * and completed delivery of the matching shutdown request/READY exchange.
 * Nonce generation and outer bus endpoint/framing are outside this module. */
bool sd_arm(sd_context *p,uint32_t session,const uint8_t nonce[16],uint32_t now);
void sd_disarm(sd_context *p);
bool sd_encode(uint8_t out[SD_PAYLOAD_SIZE],uint8_t kind,uint32_t session,
               const uint8_t nonce[16]);
/* Only decoded head-controller control payloads may enter here. Never feed
 * ordinary servo responses as trusted head messages. RX time is captured by
 * the actual receive ISR/DMA completion, not replaced with a new poll time. */
sd_result sd_receive(sd_context *p,const uint8_t *payload,size_t length,
                     bool head_transport_valid,uint32_t now,uint32_t RX_done_at);
/* Head ACK means its OS shutdown job was accepted. Validate the complete bus
 * payload before starting an explicitly enabled prototype countdown. */
sd_result sd_receive_for_power(sd_context *p,pm_context *power,
                     const uint8_t *payload,size_t length,
                     bool head_transport_valid,uint32_t now,uint32_t RX_done_at);
bool sd_apply_to_power(sd_context *p,pm_context *power,uint32_t now);
#endif
