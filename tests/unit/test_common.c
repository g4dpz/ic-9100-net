#include "test_framework.h"
#include "common/crc32.h"
#include "common/spsc_ring.h"
#include "config/app_config.h"

static void test_crc32_known_vector(void) {
    const char *vec = "123456789";
    TEST_ASSERT_EQ(ic9100_crc32(vec, 9), 0xCBF43926u);
}

static void test_spsc_ring_basic(void) {
    uint32_t storage[4];
    spsc_ring_t ring;
    TEST_ASSERT(spsc_ring_init(&ring, storage, sizeof(uint32_t), 4));
    TEST_ASSERT_EQ(spsc_ring_count(&ring), 0);
    TEST_ASSERT_EQ(spsc_ring_free(&ring), 4);

    for (uint32_t i = 1; i <= 4; ++i) {
        TEST_ASSERT(spsc_ring_push(&ring, &i));
    }
    uint32_t extra = 99;
    TEST_ASSERT(!spsc_ring_push(&ring, &extra));
    TEST_ASSERT_EQ(spsc_ring_count(&ring), 4);

    for (uint32_t i = 1; i <= 4; ++i) {
        uint32_t val = 0;
        TEST_ASSERT(spsc_ring_pop(&ring, &val));
        TEST_ASSERT_EQ(val, i);
    }
    uint32_t empty = 0;
    TEST_ASSERT(!spsc_ring_pop(&ring, &empty));
}

static void test_app_config_defaults_and_crc(void) {
    app_config_t cfg;
    app_config_set_defaults(&cfg);
    TEST_ASSERT(app_config_validate(&cfg));
    TEST_ASSERT_EQ(cfg.civ_radio_addr, 0x7Cu);
    TEST_ASSERT_EQ(cfg.civ_baud, 19200u);
    TEST_ASSERT_EQ(cfg.ctrl_port, 50001u);
    TEST_ASSERT_EQ(cfg.civ_port, 50002u);
    TEST_ASSERT_EQ(cfg.audio_port, 50003u);

    /* Corrupting a field must invalidate CRC */
    cfg.civ_baud = 9600u;
    TEST_ASSERT(!app_config_validate(&cfg));
    app_config_update_crc(&cfg);
    TEST_ASSERT(app_config_validate(&cfg));

    /* Save/load roundtrip */
    TEST_ASSERT(app_config_save(&cfg));
    app_config_t loaded;
    TEST_ASSERT(app_config_load(&loaded));
    TEST_ASSERT_EQ(loaded.civ_baud, 9600u);
}

int main(void) {
    printf("Running common/config unit tests...\n");
    RUN_TEST(test_crc32_known_vector);
    RUN_TEST(test_spsc_ring_basic);
    RUN_TEST(test_app_config_defaults_and_crc);
    TEST_SUMMARY();
}
