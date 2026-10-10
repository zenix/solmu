/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* VPN manager unit tests — config parsing and state machine (no real WireGuard). */
#include "unity.h"
#include "vpn_mgr.h"
#include "cJSON.h"
#include <string.h>

#ifdef CONFIG_GATEWAY_VPN_ENABLED

/* ---------------------------------------------------------------------------
 * Test: no wireguard section → VPN disabled, init returns ESP_OK
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_init no wireguard section returns OK disabled", "[vpn_mgr]")
{
    /* Ensure clean state */
    vpn_mgr_stop();

    cJSON *cfg = cJSON_Parse("{\"pipelines\":[]}");
    TEST_ASSERT_NOT_NULL(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_init(cfg));
    TEST_ASSERT_FALSE(vpn_mgr_is_configured());
    TEST_ASSERT_EQUAL(VPN_STATE_DISABLED, vpn_mgr_get_state());
    TEST_ASSERT_FALSE(vpn_mgr_is_connected());
    TEST_ASSERT_NULL(vpn_mgr_get_tunnel_ip());

    cJSON_Delete(cfg);

    /* Cleanup */
    vpn_mgr_stop();
}

/* ---------------------------------------------------------------------------
 * Test: wireguard section with enabled=false → VPN disabled
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_init enabled false disables VPN", "[vpn_mgr]")
{
    vpn_mgr_stop();

    const char *json =
        "{"
          "\"wireguard\":{"
            "\"enabled\":false,"
            "\"private_key\":\"dGVzdGtleQ==\","
            "\"address\":\"10.0.0.2\","
            "\"peer\":{"
              "\"public_key\":\"cGVlcmtleQ==\","
              "\"endpoint\":\"vpn.example.com:51820\","
              "\"allowed_ips\":\"10.0.0.0/24\""
            "}"
          "}"
        "}";
    cJSON *cfg = cJSON_Parse(json);
    TEST_ASSERT_NOT_NULL(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_init(cfg));
    TEST_ASSERT_FALSE(vpn_mgr_is_configured());
    TEST_ASSERT_EQUAL(VPN_STATE_DISABLED, vpn_mgr_get_state());

    cJSON_Delete(cfg);
    vpn_mgr_stop();
}

/* ---------------------------------------------------------------------------
 * Test: valid config → VPN configured, state disabled (not started yet)
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_init valid config sets configured", "[vpn_mgr]")
{
    vpn_mgr_stop();

    const char *json =
        "{"
          "\"wireguard\":{"
            "\"private_key\":\"YWJjZGVmZ2hpamtsbW5vcHFyc3R1dnd4eXoxMjM0NTY3OA==\","
            "\"address\":\"10.0.0.2\","
            "\"netmask\":\"255.255.255.0\","
            "\"peer\":{"
              "\"public_key\":\"cGVlcnB1YmxpY2tleWJhc2U2NHN0cmluZ3Rlc3Q=\","
              "\"endpoint\":\"vpn.example.com:51820\","
              "\"allowed_ips\":\"10.0.0.0/24, 172.16.0.0/12\","
              "\"persistent_keepalive\":25"
            "},"
            "\"reconnect_interval_sec\":15"
          "}"
        "}";
    cJSON *cfg = cJSON_Parse(json);
    TEST_ASSERT_NOT_NULL(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_init(cfg));
    TEST_ASSERT_TRUE(vpn_mgr_is_configured());
    TEST_ASSERT_EQUAL(VPN_STATE_DISABLED, vpn_mgr_get_state());
    TEST_ASSERT_FALSE(vpn_mgr_is_connected());

    /* Peer endpoint should be queryable */
    const char *ep = vpn_mgr_get_peer_endpoint();
    TEST_ASSERT_NOT_NULL(ep);
    TEST_ASSERT_NOT_NULL(strstr(ep, "vpn.example.com"));
    TEST_ASSERT_NOT_NULL(strstr(ep, "51820"));

    cJSON_Delete(cfg);
    vpn_mgr_stop();
}

/* ---------------------------------------------------------------------------
 * Test: missing private_key → init fails
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_init missing private_key fails", "[vpn_mgr]")
{
    vpn_mgr_stop();

    const char *json =
        "{"
          "\"wireguard\":{"
            "\"address\":\"10.0.0.2\","
            "\"peer\":{"
              "\"public_key\":\"cGVlcmtleQ==\","
              "\"endpoint\":\"vpn.example.com:51820\""
            "}"
          "}"
        "}";
    cJSON *cfg = cJSON_Parse(json);
    TEST_ASSERT_NOT_NULL(cfg);

    TEST_ASSERT_NOT_EQUAL(ESP_OK, vpn_mgr_init(cfg));
    TEST_ASSERT_FALSE(vpn_mgr_is_configured());

    cJSON_Delete(cfg);
}

/* ---------------------------------------------------------------------------
 * Test: missing peer section → init fails
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_init missing peer section fails", "[vpn_mgr]")
{
    vpn_mgr_stop();

    const char *json =
        "{"
          "\"wireguard\":{"
            "\"private_key\":\"dGVzdGtleQ==\","
            "\"address\":\"10.0.0.2\""
          "}"
        "}";
    cJSON *cfg = cJSON_Parse(json);
    TEST_ASSERT_NOT_NULL(cfg);

    TEST_ASSERT_NOT_EQUAL(ESP_OK, vpn_mgr_init(cfg));

    cJSON_Delete(cfg);
}

/* ---------------------------------------------------------------------------
 * Test: NULL config → VPN disabled gracefully
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_init null config returns OK", "[vpn_mgr]")
{
    vpn_mgr_stop();

    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_init(NULL));
    TEST_ASSERT_FALSE(vpn_mgr_is_configured());

    vpn_mgr_stop();
}

/* ---------------------------------------------------------------------------
 * Test: wait_connected returns OK immediately when VPN not configured
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_wait_connected returns OK when not configured", "[vpn_mgr]")
{
    vpn_mgr_stop();

    /* No init — should return OK immediately */
    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_wait_connected(5));
}

/* ---------------------------------------------------------------------------
 * Test: endpoint parsing — host:port
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_init parses endpoint port correctly", "[vpn_mgr]")
{
    vpn_mgr_stop();

    const char *json =
        "{"
          "\"wireguard\":{"
            "\"private_key\":\"dGVzdGtleQ==\","
            "\"address\":\"10.0.0.5\","
            "\"peer\":{"
              "\"public_key\":\"cGVlcmtleQ==\","
              "\"endpoint\":\"192.168.1.100:12345\","
              "\"allowed_ips\":\"10.0.0.0/24\""
            "}"
          "}"
        "}";
    cJSON *cfg = cJSON_Parse(json);
    TEST_ASSERT_NOT_NULL(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_init(cfg));
    TEST_ASSERT_TRUE(vpn_mgr_is_configured());

    const char *ep = vpn_mgr_get_peer_endpoint();
    TEST_ASSERT_NOT_NULL(ep);
    TEST_ASSERT_EQUAL_STRING("192.168.1.100:12345", ep);

    cJSON_Delete(cfg);
    vpn_mgr_stop();
}

/* ---------------------------------------------------------------------------
 * Test: default netmask when not specified
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_init uses default netmask", "[vpn_mgr]")
{
    vpn_mgr_stop();

    const char *json =
        "{"
          "\"wireguard\":{"
            "\"private_key\":\"dGVzdGtleQ==\","
            "\"address\":\"10.0.0.2\","
            "\"peer\":{"
              "\"public_key\":\"cGVlcmtleQ==\","
              "\"endpoint\":\"vpn.test.com:51820\","
              "\"allowed_ips\":\"10.0.0.0/24\""
            "}"
          "}"
        "}";
    cJSON *cfg = cJSON_Parse(json);
    TEST_ASSERT_NOT_NULL(cfg);

    /* Should succeed without netmask (uses default 255.255.255.0) */
    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_init(cfg));
    TEST_ASSERT_TRUE(vpn_mgr_is_configured());

    cJSON_Delete(cfg);
    vpn_mgr_stop();
}

/* ---------------------------------------------------------------------------
 * Test: double init without stop → returns INVALID_STATE
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_init double init returns invalid state", "[vpn_mgr]")
{
    vpn_mgr_stop();

    const char *json =
        "{"
          "\"wireguard\":{"
            "\"private_key\":\"dGVzdGtleQ==\","
            "\"address\":\"10.0.0.2\","
            "\"peer\":{"
              "\"public_key\":\"cGVlcmtleQ==\","
              "\"endpoint\":\"vpn.example.com:51820\","
              "\"allowed_ips\":\"10.0.0.0/24\""
            "}"
          "}"
        "}";
    cJSON *cfg = cJSON_Parse(json);
    TEST_ASSERT_NOT_NULL(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_init(cfg));
    TEST_ASSERT_TRUE(vpn_mgr_is_configured());

    /* Second init without stop should fail */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, vpn_mgr_init(cfg));

    cJSON_Delete(cfg);
    vpn_mgr_stop();
}

/* ---------------------------------------------------------------------------
 * Test: stop when not initialised → no crash, returns OK
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_stop when uninitialised returns OK", "[vpn_mgr]")
{
    vpn_mgr_stop(); /* ensure clean */
    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_stop());
    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_stop()); /* double stop also fine */
}

/* ---------------------------------------------------------------------------
 * Test: reload with no VPN before or after → no-op, returns OK
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_reload no vpn before or after is noop", "[vpn_mgr]")
{
    vpn_mgr_stop();

    /* Init without wireguard section */
    cJSON *cfg1 = cJSON_Parse("{\"pipelines\":[]}");
    TEST_ASSERT_NOT_NULL(cfg1);
    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_init(cfg1));
    cJSON_Delete(cfg1);

    /* Reload with another config that also has no wireguard */
    cJSON *cfg2 = cJSON_Parse("{\"pipelines\":[],\"foo\":1}");
    TEST_ASSERT_NOT_NULL(cfg2);
    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_reload(cfg2));
    TEST_ASSERT_FALSE(vpn_mgr_is_configured());
    cJSON_Delete(cfg2);

    vpn_mgr_stop();
}

/* ---------------------------------------------------------------------------
 * Test: reload removes wireguard section → VPN disabled
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_reload removes vpn when wireguard removed", "[vpn_mgr]")
{
    vpn_mgr_stop();

    const char *json_with =
        "{"
          "\"wireguard\":{"
            "\"private_key\":\"dGVzdGtleQ==\","
            "\"address\":\"10.0.0.2\","
            "\"peer\":{"
              "\"public_key\":\"cGVlcmtleQ==\","
              "\"endpoint\":\"vpn.example.com:51820\","
              "\"allowed_ips\":\"10.0.0.0/24\""
            "}"
          "}"
        "}";
    cJSON *cfg1 = cJSON_Parse(json_with);
    TEST_ASSERT_NOT_NULL(cfg1);
    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_init(cfg1));
    TEST_ASSERT_TRUE(vpn_mgr_is_configured());
    cJSON_Delete(cfg1);

    /* Reload with config that has no wireguard section */
    cJSON *cfg2 = cJSON_Parse("{\"pipelines\":[]}");
    TEST_ASSERT_NOT_NULL(cfg2);
    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_reload(cfg2));
    TEST_ASSERT_FALSE(vpn_mgr_is_configured());
    cJSON_Delete(cfg2);

    vpn_mgr_stop();
}

/* ---------------------------------------------------------------------------
 * Test: missing peer endpoint → init fails
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_init missing peer endpoint fails", "[vpn_mgr]")
{
    vpn_mgr_stop();

    const char *json =
        "{"
          "\"wireguard\":{"
            "\"private_key\":\"dGVzdGtleQ==\","
            "\"address\":\"10.0.0.2\","
            "\"peer\":{"
              "\"public_key\":\"cGVlcmtleQ==\","
              "\"allowed_ips\":\"10.0.0.0/24\""
            "}"
          "}"
        "}";
    cJSON *cfg = cJSON_Parse(json);
    TEST_ASSERT_NOT_NULL(cfg);

    TEST_ASSERT_NOT_EQUAL(ESP_OK, vpn_mgr_init(cfg));
    TEST_ASSERT_FALSE(vpn_mgr_is_configured());

    cJSON_Delete(cfg);
}

/* ---------------------------------------------------------------------------
 * Test: missing peer public_key → init fails
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_init missing peer public_key fails", "[vpn_mgr]")
{
    vpn_mgr_stop();

    const char *json =
        "{"
          "\"wireguard\":{"
            "\"private_key\":\"dGVzdGtleQ==\","
            "\"address\":\"10.0.0.2\","
            "\"peer\":{"
              "\"endpoint\":\"vpn.example.com:51820\","
              "\"allowed_ips\":\"10.0.0.0/24\""
            "}"
          "}"
        "}";
    cJSON *cfg = cJSON_Parse(json);
    TEST_ASSERT_NOT_NULL(cfg);

    TEST_ASSERT_NOT_EQUAL(ESP_OK, vpn_mgr_init(cfg));

    cJSON_Delete(cfg);
}

/* ---------------------------------------------------------------------------
 * Test: missing address → init fails
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_init missing address fails", "[vpn_mgr]")
{
    vpn_mgr_stop();

    const char *json =
        "{"
          "\"wireguard\":{"
            "\"private_key\":\"dGVzdGtleQ==\","
            "\"peer\":{"
              "\"public_key\":\"cGVlcmtleQ==\","
              "\"endpoint\":\"vpn.example.com:51820\","
              "\"allowed_ips\":\"10.0.0.0/24\""
            "}"
          "}"
        "}";
    cJSON *cfg = cJSON_Parse(json);
    TEST_ASSERT_NOT_NULL(cfg);

    TEST_ASSERT_NOT_EQUAL(ESP_OK, vpn_mgr_init(cfg));

    cJSON_Delete(cfg);
}

/* ---------------------------------------------------------------------------
 * Test: endpoint without port uses default 51820
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_init endpoint without port uses default", "[vpn_mgr]")
{
    vpn_mgr_stop();

    const char *json =
        "{"
          "\"wireguard\":{"
            "\"private_key\":\"dGVzdGtleQ==\","
            "\"address\":\"10.0.0.2\","
            "\"peer\":{"
              "\"public_key\":\"cGVlcmtleQ==\","
              "\"endpoint\":\"vpn.example.com\","
              "\"allowed_ips\":\"10.0.0.0/24\""
            "}"
          "}"
        "}";
    cJSON *cfg = cJSON_Parse(json);
    TEST_ASSERT_NOT_NULL(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_init(cfg));
    TEST_ASSERT_TRUE(vpn_mgr_is_configured());

    const char *ep = vpn_mgr_get_peer_endpoint();
    TEST_ASSERT_NOT_NULL(ep);
    TEST_ASSERT_EQUAL_STRING("vpn.example.com:51820", ep);

    cJSON_Delete(cfg);
    vpn_mgr_stop();
}

/* ---------------------------------------------------------------------------
 * Test: tunnel_ip returns NULL when not connected
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_get_tunnel_ip null when not connected", "[vpn_mgr]")
{
    vpn_mgr_stop();

    const char *json =
        "{"
          "\"wireguard\":{"
            "\"private_key\":\"dGVzdGtleQ==\","
            "\"address\":\"10.0.0.2\","
            "\"peer\":{"
              "\"public_key\":\"cGVlcmtleQ==\","
              "\"endpoint\":\"vpn.example.com:51820\","
              "\"allowed_ips\":\"10.0.0.0/24\""
            "}"
          "}"
        "}";
    cJSON *cfg = cJSON_Parse(json);
    TEST_ASSERT_NOT_NULL(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_init(cfg));
    TEST_ASSERT_TRUE(vpn_mgr_is_configured());
    /* Not started/connected — should return NULL */
    TEST_ASSERT_NULL(vpn_mgr_get_tunnel_ip());

    cJSON_Delete(cfg);
    vpn_mgr_stop();
}

/* ---------------------------------------------------------------------------
 * Test: start when not configured is a no-op (returns OK)
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_start not configured returns OK", "[vpn_mgr]")
{
    vpn_mgr_stop();

    /* Init without wireguard → not configured */
    cJSON *cfg = cJSON_Parse("{\"pipelines\":[]}");
    TEST_ASSERT_NOT_NULL(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_init(cfg));
    cJSON_Delete(cfg);

    /* Start should be a no-op */
    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_start());
    TEST_ASSERT_FALSE(vpn_mgr_is_connected());

    vpn_mgr_stop();
}

/* ---------------------------------------------------------------------------
 * Test: custom DNS and listen_port are accepted
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_init accepts dns and listen_port", "[vpn_mgr]")
{
    vpn_mgr_stop();

    const char *json =
        "{"
          "\"wireguard\":{"
            "\"private_key\":\"dGVzdGtleQ==\","
            "\"address\":\"10.0.0.2\","
            "\"dns\":\"1.1.1.1\","
            "\"listen_port\":51821,"
            "\"peer\":{"
              "\"public_key\":\"cGVlcmtleQ==\","
              "\"endpoint\":\"vpn.example.com:51820\","
              "\"allowed_ips\":\"10.0.0.0/24\""
            "}"
          "}"
        "}";
    cJSON *cfg = cJSON_Parse(json);
    TEST_ASSERT_NOT_NULL(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_init(cfg));
    TEST_ASSERT_TRUE(vpn_mgr_is_configured());

    cJSON_Delete(cfg);
    vpn_mgr_stop();
}

/* ---------------------------------------------------------------------------
 * Test: empty private_key string → init fails
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_init empty private_key fails", "[vpn_mgr]")
{
    vpn_mgr_stop();

    const char *json =
        "{"
          "\"wireguard\":{"
            "\"private_key\":\"\","
            "\"address\":\"10.0.0.2\","
            "\"peer\":{"
              "\"public_key\":\"cGVlcmtleQ==\","
              "\"endpoint\":\"vpn.example.com:51820\""
            "}"
          "}"
        "}";
    cJSON *cfg = cJSON_Parse(json);
    TEST_ASSERT_NOT_NULL(cfg);

    TEST_ASSERT_NOT_EQUAL(ESP_OK, vpn_mgr_init(cfg));

    cJSON_Delete(cfg);
}

/* ---------------------------------------------------------------------------
 * Test: reload with NULL config → graceful
 * ------------------------------------------------------------------------- */
TEST_CASE("vpn_mgr_reload null config disables vpn", "[vpn_mgr]")
{
    vpn_mgr_stop();

    const char *json =
        "{"
          "\"wireguard\":{"
            "\"private_key\":\"dGVzdGtleQ==\","
            "\"address\":\"10.0.0.2\","
            "\"peer\":{"
              "\"public_key\":\"cGVlcmtleQ==\","
              "\"endpoint\":\"vpn.example.com:51820\","
              "\"allowed_ips\":\"10.0.0.0/24\""
            "}"
          "}"
        "}";
    cJSON *cfg = cJSON_Parse(json);
    TEST_ASSERT_NOT_NULL(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_init(cfg));
    TEST_ASSERT_TRUE(vpn_mgr_is_configured());
    cJSON_Delete(cfg);

    /* Reload with NULL → removes VPN */
    TEST_ASSERT_EQUAL(ESP_OK, vpn_mgr_reload(NULL));
    TEST_ASSERT_FALSE(vpn_mgr_is_configured());

    vpn_mgr_stop();
}

#endif /* CONFIG_GATEWAY_VPN_ENABLED */
