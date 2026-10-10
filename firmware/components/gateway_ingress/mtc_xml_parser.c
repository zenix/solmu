/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * mtc_xml_parser.c — SAX parser for MTConnect XML using yxml.
 *
 * State machine walks the MTConnect XML structure:
 *   MTConnectStreams > Header (extract nextSequence)
 *                    > Streams > DeviceStream (match name)
 *                      > ComponentStream (capture name)
 *                        > Samples|Events|Condition (category)
 *                          > <DataItem> (extract attrs + content, emit via callback)
 */

#include "mtc_xml_parser.h"
#include "yxml.h"
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define YXML_STACK_SIZE  1024

typedef enum {
    PS_IDLE = 0,
    PS_HEADER,
    PS_STREAMS,
    PS_DEVICE_STREAM,
    PS_COMPONENT_STREAM,
    PS_CATEGORY,
    PS_DATA_ITEM,
} parse_phase_t;

struct mtc_parse_state {
    yxml_t           yxml;
    unsigned char    yxml_stack[YXML_STACK_SIZE];

    /* Config */
    char             mtc_device[64];
    char             data_items[MTC_MAX_DATA_ITEMS][MTC_DATA_ITEM_NAME_LEN];
    int              data_item_count;
    mtc_item_cb_t    cb;
    void            *user_data;

    /* Parse state */
    parse_phase_t    phase;
    int              depth;          /* XML nesting depth */
    int              phase_depth;    /* depth at which current phase was entered */

    /* Extracted values */
    int64_t          next_sequence;

    /* Current data item being built */
    char             cur_elem[MTC_DATA_ITEM_NAME_LEN];
    char             cur_id[MTC_DATA_ITEM_NAME_LEN];
    char             cur_timestamp[32];
    char             cur_sub_type[MTC_DATA_ITEM_NAME_LEN];
    char             cur_component[MTC_DATA_ITEM_NAME_LEN];
    char             cur_category[16];
    char             cur_value[MTC_VALUE_BUF_LEN];
    int              cur_value_len;
    bool             in_data_item;

    /* Attribute capture */
    char             attr_buf[64];
    int              attr_buf_len;
    enum { ATTR_NONE, ATTR_NEXT_SEQ, ATTR_DATA_ITEM_ID, ATTR_TIMESTAMP,
           ATTR_SUB_TYPE, ATTR_NAME, ATTR_COMPONENT_ID } attr_target;
};

static bool match_data_item(const mtc_parse_state_t *ps, const char *name)
{
    if (ps->data_item_count == 0) return true;
    for (int i = 0; i < ps->data_item_count; i++) {
        if (strcmp(ps->data_items[i], name) == 0) return true;
    }
    return false;
}

static void emit_item(mtc_parse_state_t *ps)
{
    if (!ps->cb || !ps->in_data_item) return;

    mtc_data_item_t item = {
        .elem_name    = ps->cur_elem,
        .data_item_id = ps->cur_id,
        .timestamp    = ps->cur_timestamp,
        .sub_type     = ps->cur_sub_type,
        .component    = ps->cur_component,
        .category     = ps->cur_category,
        .value        = ps->cur_value,
    };
    ps->cb(&item, ps->user_data);
}

static void reset_cur_item(mtc_parse_state_t *ps)
{
    ps->cur_elem[0] = '\0';
    ps->cur_id[0] = '\0';
    ps->cur_timestamp[0] = '\0';
    ps->cur_sub_type[0] = '\0';
    ps->cur_value[0] = '\0';
    ps->cur_value_len = 0;
    ps->in_data_item = false;
}

static void attr_buf_reset(mtc_parse_state_t *ps)
{
    ps->attr_buf[0] = '\0';
    ps->attr_buf_len = 0;
    ps->attr_target = ATTR_NONE;
}

static void attr_buf_append(mtc_parse_state_t *ps, const char *data)
{
    while (*data && ps->attr_buf_len < (int)sizeof(ps->attr_buf) - 1) {
        ps->attr_buf[ps->attr_buf_len++] = *data++;
    }
    ps->attr_buf[ps->attr_buf_len] = '\0';
}

static void attr_buf_commit(mtc_parse_state_t *ps)
{
    switch (ps->attr_target) {
    case ATTR_NEXT_SEQ: {
        char *end;
        int64_t val = strtoll(ps->attr_buf, &end, 10);
        if (end != ps->attr_buf) ps->next_sequence = val;
        break;
    }
    case ATTR_DATA_ITEM_ID:
        strncpy(ps->cur_id, ps->attr_buf, sizeof(ps->cur_id) - 1);
        break;
    case ATTR_TIMESTAMP:
        strncpy(ps->cur_timestamp, ps->attr_buf, sizeof(ps->cur_timestamp) - 1);
        break;
    case ATTR_SUB_TYPE:
        strncpy(ps->cur_sub_type, ps->attr_buf, sizeof(ps->cur_sub_type) - 1);
        break;
    case ATTR_NAME:
        /* Handled at YXML_ATTREND — never reaches attr_buf_commit */
        break;
    default:
        break;
    }
    ps->attr_target = ATTR_NONE;
}

mtc_parse_state_t *mtc_parser_create(const char *mtc_device,
                                      const char data_items[][MTC_DATA_ITEM_NAME_LEN],
                                      int data_item_count,
                                      mtc_item_cb_t cb, void *user_data)
{
    mtc_parse_state_t *ps = calloc(1, sizeof(mtc_parse_state_t));
    if (!ps) return NULL;

    if (mtc_device && mtc_device[0]) {
        strncpy(ps->mtc_device, mtc_device, sizeof(ps->mtc_device) - 1);
    }

    if (data_items && data_item_count > 0) {
        if (data_item_count > MTC_MAX_DATA_ITEMS) data_item_count = MTC_MAX_DATA_ITEMS;
        ps->data_item_count = data_item_count;
        for (int i = 0; i < data_item_count; i++) {
            strncpy(ps->data_items[i], data_items[i], MTC_DATA_ITEM_NAME_LEN - 1);
        }
    }

    ps->cb = cb;
    ps->user_data = user_data;
    ps->next_sequence = -1;

    yxml_init(&ps->yxml, ps->yxml_stack, YXML_STACK_SIZE);
    return ps;
}

void mtc_parser_reset(mtc_parse_state_t *ps)
{
    if (!ps) return;
    ps->phase = PS_IDLE;
    ps->depth = 0;
    ps->phase_depth = 0;
    ps->next_sequence = -1;
    ps->cur_component[0] = '\0';
    ps->cur_category[0] = '\0';
    reset_cur_item(ps);
    attr_buf_reset(ps);
    yxml_init(&ps->yxml, ps->yxml_stack, YXML_STACK_SIZE);
}

void mtc_parser_feed(mtc_parse_state_t *ps, const char *data, size_t len)
{
    if (!ps || !data || len == 0) return;

    for (size_t i = 0; i < len; i++) {
        yxml_ret_t r = yxml_parse(&ps->yxml, data[i]);
        if (r < 0) return; /* parse error — stop */

        switch (r) {
        case YXML_ELEMSTART: {
            ps->depth++;
            const char *elem = ps->yxml.elem;

            switch (ps->phase) {
            case PS_IDLE:
                if (strcmp(elem, "Header") == 0) {
                    ps->phase = PS_HEADER;
                    ps->phase_depth = ps->depth;
                } else if (strcmp(elem, "Streams") == 0) {
                    ps->phase = PS_STREAMS;
                    ps->phase_depth = ps->depth;
                }
                break;

            case PS_HEADER:
                /* Ignore nested elements in Header */
                break;

            case PS_STREAMS:
                if (strcmp(elem, "DeviceStream") == 0) {
                    ps->phase = PS_DEVICE_STREAM;
                    ps->phase_depth = ps->depth;
                    /* Will check name attr in ATTREND */
                }
                break;

            case PS_DEVICE_STREAM:
                if (strcmp(elem, "ComponentStream") == 0) {
                    ps->phase = PS_COMPONENT_STREAM;
                    ps->phase_depth = ps->depth;
                }
                break;

            case PS_COMPONENT_STREAM:
                if (strcmp(elem, "Samples") == 0 ||
                    strcmp(elem, "Events") == 0 ||
                    strcmp(elem, "Condition") == 0) {
                    strncpy(ps->cur_category, elem, sizeof(ps->cur_category) - 1);
                    ps->phase = PS_CATEGORY;
                    ps->phase_depth = ps->depth;
                }
                break;

            case PS_CATEGORY:
                /* This is a data item element */
                reset_cur_item(ps);
                strncpy(ps->cur_elem, elem, sizeof(ps->cur_elem) - 1);
                ps->in_data_item = true;
                ps->phase = PS_DATA_ITEM;
                ps->phase_depth = ps->depth;
                break;

            case PS_DATA_ITEM:
                /* Nested element inside data item — ignore */
                break;
            }
            break;
        }

        case YXML_ELEMEND: {
            switch (ps->phase) {
            case PS_DATA_ITEM:
                if (ps->depth == ps->phase_depth) {
                    /* Emit if it matches our filter */
                    if (match_data_item(ps, ps->cur_elem)) {
                        emit_item(ps);
                    }
                    reset_cur_item(ps);
                    ps->phase = PS_CATEGORY;
                    /* Restore category phase_depth: one level up */
                    ps->phase_depth = ps->depth - 1;
                }
                break;

            case PS_CATEGORY:
                if (ps->depth == ps->phase_depth) {
                    ps->cur_category[0] = '\0';
                    ps->phase = PS_COMPONENT_STREAM;
                    ps->phase_depth = ps->depth - 1;
                }
                break;

            case PS_COMPONENT_STREAM:
                if (ps->depth == ps->phase_depth) {
                    ps->cur_component[0] = '\0';
                    ps->phase = PS_DEVICE_STREAM;
                    ps->phase_depth = ps->depth - 1;
                }
                break;

            case PS_DEVICE_STREAM:
                if (ps->depth == ps->phase_depth) {
                    ps->phase = PS_STREAMS;
                    ps->phase_depth = ps->depth - 1;
                }
                break;

            case PS_STREAMS:
                if (ps->depth == ps->phase_depth) {
                    ps->phase = PS_IDLE;
                }
                break;

            case PS_HEADER:
                if (ps->depth == ps->phase_depth) {
                    ps->phase = PS_IDLE;
                }
                break;

            default:
                break;
            }
            ps->depth--;
            break;
        }

        case YXML_ATTRSTART: {
            attr_buf_reset(ps);
            const char *attr = ps->yxml.attr;

            if (ps->phase == PS_HEADER && strcmp(attr, "nextSequence") == 0) {
                ps->attr_target = ATTR_NEXT_SEQ;
            } else if (ps->phase == PS_DATA_ITEM) {
                if (strcmp(attr, "dataItemId") == 0) {
                    ps->attr_target = ATTR_DATA_ITEM_ID;
                } else if (strcmp(attr, "timestamp") == 0) {
                    ps->attr_target = ATTR_TIMESTAMP;
                } else if (strcmp(attr, "subType") == 0) {
                    ps->attr_target = ATTR_SUB_TYPE;
                }
            } else if (ps->phase == PS_DEVICE_STREAM && strcmp(attr, "name") == 0) {
                ps->attr_target = ATTR_NAME;
            } else if (ps->phase == PS_COMPONENT_STREAM && strcmp(attr, "name") == 0) {
                ps->attr_target = ATTR_NAME;
            }
            break;
        }

        case YXML_ATTRVAL:
            if (ps->attr_target != ATTR_NONE) {
                attr_buf_append(ps, ps->yxml.data);
            }
            break;

        case YXML_ATTREND:
            if (ps->attr_target == ATTR_NAME) {
                if (ps->phase == PS_DEVICE_STREAM) {
                    /* Check device name filter */
                    if (ps->mtc_device[0] && strcmp(ps->attr_buf, ps->mtc_device) != 0) {
                        /* Skip this DeviceStream — revert to PS_STREAMS */
                        ps->phase = PS_STREAMS;
                        ps->phase_depth = ps->depth - 1;
                    }
                } else if (ps->phase == PS_COMPONENT_STREAM) {
                    strncpy(ps->cur_component, ps->attr_buf, sizeof(ps->cur_component) - 1);
                }
            } else {
                attr_buf_commit(ps);
            }
            attr_buf_reset(ps);
            break;

        case YXML_CONTENT:
            if (ps->phase == PS_DATA_ITEM && ps->in_data_item) {
                const char *d = ps->yxml.data;
                while (*d && ps->cur_value_len < MTC_VALUE_BUF_LEN - 1) {
                    ps->cur_value[ps->cur_value_len++] = *d++;
                }
                ps->cur_value[ps->cur_value_len] = '\0';
            }
            break;

        default:
            break;
        }
    }
}

int64_t mtc_parser_get_next_sequence(const mtc_parse_state_t *ps)
{
    if (!ps) return -1;
    return ps->next_sequence;
}

void mtc_parser_destroy(mtc_parse_state_t *ps)
{
    free(ps);
}
