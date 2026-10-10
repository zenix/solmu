/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * mtc_xml_parser.h — SAX-based MTConnect XML parser using yxml.
 *
 * Extracts data items from MTConnect /current and /sample XML responses.
 * Designed for streaming: feed chunks via mtc_parser_feed() and receive
 * parsed data items through a callback.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MTC_MAX_DATA_ITEMS      16
#define MTC_DATA_ITEM_NAME_LEN  32
#define MTC_VALUE_BUF_LEN       64

typedef struct {
    const char *elem_name;     /* "SpindleSpeed", "Position", etc. */
    const char *data_item_id;  /* dataItemId attribute */
    const char *timestamp;     /* ISO 8601 from attribute */
    const char *sub_type;      /* e.g. "ACTUAL" */
    const char *component;     /* ComponentStream name */
    const char *category;      /* "Samples", "Events", "Condition" */
    const char *value;         /* text content */
} mtc_data_item_t;

typedef void (*mtc_item_cb_t)(const mtc_data_item_t *item, void *user_data);

typedef struct mtc_parse_state mtc_parse_state_t;

/**
 * Create a parser instance.
 *
 * @param mtc_device   DeviceStream name filter (NULL or "" to accept all devices)
 * @param data_items   Array of element names to extract (NULL or count==0 to accept all)
 * @param data_item_count  Number of entries in data_items
 * @param cb           Callback invoked for each matched data item
 * @param user_data    Opaque pointer passed to callback
 * @return Heap-allocated parser state, or NULL on failure.
 */
mtc_parse_state_t *mtc_parser_create(const char *mtc_device,
                                      const char data_items[][MTC_DATA_ITEM_NAME_LEN],
                                      int data_item_count,
                                      mtc_item_cb_t cb, void *user_data);

/** Reset parser state for a new XML document (reuse allocation). */
void mtc_parser_reset(mtc_parse_state_t *ps);

/** Feed a chunk of XML data to the parser. */
void mtc_parser_feed(mtc_parse_state_t *ps, const char *data, size_t len);

/** Return the nextSequence value extracted from the Header element, or -1 if not found. */
int64_t mtc_parser_get_next_sequence(const mtc_parse_state_t *ps);

/** Destroy parser and free all resources. */
void mtc_parser_destroy(mtc_parse_state_t *ps);

#ifdef __cplusplus
}
#endif
