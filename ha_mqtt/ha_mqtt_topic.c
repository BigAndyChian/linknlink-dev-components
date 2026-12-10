#include "ha_mqtt_topic.h"

#include <stdio.h>
#include <string.h>

#include "app_init.h"
#include "app_util.h"

static const char *const s_comp_str[HA_MQTT_COMP_MAX] = {
    [HA_MQTT_COMP_SENSOR] = "sensor",
    [HA_MQTT_COMP_BINARY_SENSOR] = "binary_sensor",
    [HA_MQTT_COMP_TEXT_SENSOR] = "sensor",
    [HA_MQTT_COMP_TEXT] = "text",
    [HA_MQTT_COMP_SWITCH] = "switch",
    [HA_MQTT_COMP_SELECT] = "select",
    [HA_MQTT_COMP_NUMBER] = "number",
    [HA_MQTT_COMP_BUTTON] = "button",
    [HA_MQTT_COMP_EVENT] = "event",
    [HA_MQTT_COMP_CLIMATE] = "climate",
    [HA_MQTT_COMP_LIGHT] = "light",
    [HA_MQTT_COMP_COVER] = "cover",
    [HA_MQTT_COMP_UPDATE] = "update",
};

const char *ha_mqtt_comp_str(ha_mqtt_comp_t comp)
{
    if ((unsigned) comp >= (unsigned) HA_MQTT_COMP_MAX) {
        return NULL;
    }
    return s_comp_str[comp];
}

const char *ha_mqtt_mac_str(void)
{
    static char s_mac[13];
    if (s_mac[0] == '\0') {
        bin2hex(g_mac_addr, s_mac, 6, sizeof(s_mac));
        for (char *p = s_mac; *p != '\0'; p++) {
            if (*p >= 'A' && *p <= 'F') {
                *p = (char) (*p - 'A' + 'a');
            }
        }
    }
    return s_mac;
}

/* snprintf() reports the length it *would* have written, so anything at or
 * beyond the buffer size means the topic was silently truncated. Treat that as
 * a hard failure rather than publishing to a malformed topic. */
static bool finish(char *buf, size_t size, int written)
{
    if (written < 0 || (size_t) written >= size) {
        if (size > 0U) {
            buf[0] = '\0';
        }
        return false;
    }
    return true;
}

static bool fail(char *buf, size_t size)
{
    if (buf != NULL && size > 0U) {
        buf[0] = '\0';
    }
    return false;
}

bool ha_mqtt_topic_discovery(char *buf, size_t size, ha_mqtt_comp_t comp,
                             uint32_t oid_hash)
{
    const char *comp_str = ha_mqtt_comp_str(comp);
    if (buf == NULL || size == 0U || comp_str == NULL) {
        return fail(buf, size);
    }
    return finish(buf, size,
                  snprintf(buf, size, "%s/%s/%s/%08lx/config",
                           HA_MQTT_DISCOVERY_PREFIX, comp_str,
                           ha_mqtt_mac_str(), (unsigned long) oid_hash));
}

static bool topic_with_suffix(char *buf, size_t size, ha_mqtt_comp_t comp,
                              uint32_t oid_hash, const char *suffix)
{
    const char *comp_str = ha_mqtt_comp_str(comp);
    if (buf == NULL || size == 0U || comp_str == NULL) {
        return fail(buf, size);
    }
    return finish(buf, size,
                  snprintf(buf, size, "%s/%s/%s/%08lx/%s", HA_MQTT_TOPIC_PREFIX,
                           ha_mqtt_mac_str(), comp_str, (unsigned long) oid_hash,
                           suffix));
}

bool ha_mqtt_topic_state(char *buf, size_t size, ha_mqtt_comp_t comp,
                         uint32_t oid_hash)
{
    return topic_with_suffix(buf, size, comp, oid_hash, "state");
}

bool ha_mqtt_topic_command(char *buf, size_t size, ha_mqtt_comp_t comp,
                           uint32_t oid_hash, const char *attr)
{
    const char *comp_str = ha_mqtt_comp_str(comp);
    if (buf == NULL || size == 0U || comp_str == NULL) {
        return fail(buf, size);
    }
    if (attr == NULL || attr[0] == '\0') {
        return topic_with_suffix(buf, size, comp, oid_hash, "set");
    }
    if (strlen(attr) >= HA_MQTT_ATTR_MAX) {
        return fail(buf, size);
    }
    return finish(buf, size,
                  snprintf(buf, size, "%s/%s/%s/%08lx/%s/set",
                           HA_MQTT_TOPIC_PREFIX, ha_mqtt_mac_str(), comp_str,
                           (unsigned long) oid_hash, attr));
}

bool ha_mqtt_topic_available(char *buf, size_t size)
{
    if (buf == NULL || size == 0U) {
        return false;
    }
    return finish(buf, size,
                  snprintf(buf, size, "%s/%s/available", HA_MQTT_TOPIC_PREFIX,
                           ha_mqtt_mac_str()));
}

bool ha_mqtt_topic_device_available(char *buf, size_t size, uint32_t device_id)
{
    if (buf == NULL || size == 0U) {
        return false;
    }
    if (device_id == 0U) {
        return ha_mqtt_topic_available(buf, size);
    }
    return finish(buf, size,
                  snprintf(buf, size, "%s/%s/device/%08lx/available",
                           HA_MQTT_TOPIC_PREFIX, ha_mqtt_mac_str(),
                           (unsigned long) device_id));
}

bool ha_mqtt_topic_command_wildcard(char *buf, size_t size, unsigned extra_levels)
{
    if (buf == NULL || size == 0U) {
        return false;
    }
    if (extra_levels == 0U) {
        return finish(buf, size,
                      snprintf(buf, size, "%s/%s/+/+/set", HA_MQTT_TOPIC_PREFIX,
                               ha_mqtt_mac_str()));
    }
    if (extra_levels == 1U) {
        return finish(buf, size,
                      snprintf(buf, size, "%s/%s/+/+/+/set", HA_MQTT_TOPIC_PREFIX,
                               ha_mqtt_mac_str()));
    }
    return fail(buf, size);
}

static const char *unique_comp_str(ha_mqtt_comp_t comp)
{
    /* text_sensor shares HA's "sensor" discovery domain with sensor, so the
     * unique_id must still distinguish them. */
    if (comp == HA_MQTT_COMP_TEXT_SENSOR) {
        return "text_sensor";
    }
    return ha_mqtt_comp_str(comp);
}

bool ha_mqtt_unique_id(char *buf, size_t size, ha_mqtt_comp_t comp,
                       uint32_t oid_hash)
{
    const char *comp_str = unique_comp_str(comp);
    if (buf == NULL || size == 0U || comp_str == NULL) {
        return fail(buf, size);
    }
    return finish(buf, size,
                  snprintf(buf, size, "%s_%s_%08lx", ha_mqtt_mac_str(),
                           comp_str, (unsigned long) oid_hash));
}

bool ha_mqtt_device_identifier(char *buf, size_t size, uint32_t device_id)
{
    if (buf == NULL || size == 0U) {
        return false;
    }
    if (device_id == 0U) {
        return finish(buf, size, snprintf(buf, size, "%s", ha_mqtt_mac_str()));
    }
    return finish(buf, size,
                  snprintf(buf, size, "%s_%08lx", ha_mqtt_mac_str(),
                           (unsigned long) device_id));
}

bool ha_mqtt_topic_parse_command(const char *topic, ha_mqtt_comp_t *comp,
                                 uint32_t *oid_hash, char *attr, size_t attr_size)
{
    if (topic == NULL || comp == NULL || oid_hash == NULL || attr == NULL ||
        attr_size == 0U) {
        return false;
    }
    attr[0] = '\0';
    *oid_hash = 0U;

    char head[64];
    const int head_len = snprintf(head, sizeof(head), "%s/%s/",
                                  HA_MQTT_TOPIC_PREFIX, ha_mqtt_mac_str());
    if (head_len < 0 || (size_t) head_len >= sizeof(head)) {
        return false;
    }
    if (strncmp(topic, head, (size_t) head_len) != 0) {
        return false;
    }

    const char *cursor = topic + head_len;
    const char *comp_end = strchr(cursor, '/');
    if (comp_end == NULL) {
        return false;
    }
    const size_t comp_len = (size_t) (comp_end - cursor);

    /* text_sensor shares the "sensor" domain with sensor, but neither has a
     * command topic, so resolving to the first match is unambiguous here. */
    ha_mqtt_comp_t found = HA_MQTT_COMP_MAX;
    for (unsigned i = 0U; i < (unsigned) HA_MQTT_COMP_MAX; i++) {
        const char *candidate = s_comp_str[i];
        if (candidate != NULL && strlen(candidate) == comp_len &&
            strncmp(candidate, cursor, comp_len) == 0) {
            found = (ha_mqtt_comp_t) i;
            break;
        }
    }
    if (found == HA_MQTT_COMP_MAX) {
        return false;
    }

    const char *hash_str = comp_end + 1;
    const char *hash_end = strchr(hash_str, '/');
    if (hash_end == NULL) {
        return false;
    }
    const size_t hash_len = (size_t) (hash_end - hash_str);
    if (hash_len == 0U || hash_len > 8U) {
        return false;
    }
    unsigned long parsed = 0UL;
    for (size_t i = 0U; i < hash_len; i++) {
        const char c = hash_str[i];
        unsigned nibble;
        if (c >= '0' && c <= '9') {
            nibble = (unsigned) (c - '0');
        } else if (c >= 'a' && c <= 'f') {
            nibble = (unsigned) (c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            nibble = (unsigned) (c - 'A' + 10);
        } else {
            return false;
        }
        parsed = (parsed << 4) | nibble;
    }

    const char *rest = hash_end + 1;
    if (strcmp(rest, "set") == 0) {
        attr[0] = '\0';
    } else {
        const char *attr_end = strchr(rest, '/');
        if (attr_end == NULL || strcmp(attr_end, "/set") != 0) {
            return false;
        }
        const size_t attr_len = (size_t) (attr_end - rest);
        if (attr_len == 0U || attr_len >= attr_size) {
            return false;
        }
        memcpy(attr, rest, attr_len);
        attr[attr_len] = '\0';
    }

    *comp = found;
    *oid_hash = (uint32_t) parsed;
    return true;
}
