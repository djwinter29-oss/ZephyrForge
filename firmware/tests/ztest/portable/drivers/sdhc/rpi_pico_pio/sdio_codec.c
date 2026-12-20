#include <zephyr/ztest.h>
#include "drivers/sdhc/rpi_pico_pio/sdio_codec.h"

#include <string.h>

static uint8_t block[512];
static uint8_t decoded[512];
static uint8_t image[2056];

static void before(void *fixture)
{
	uint32_t seed = 0x12345678u;

	(void)fixture;
	for (size_t index = 0u; index < sizeof(block); index++) {
		seed = seed * 1103515245u + 12345u;
		block[index] = (uint8_t)(seed >> 16u);
	}
	memset(decoded, 0, sizeof(decoded));
	memset(image, 0, sizeof(image));
}

ZTEST_SUITE(sdio_codec, NULL, NULL, before, NULL, NULL);

/* Bit-serial CRC16 reference, MSB first. */
static uint16_t crc16_bits(const uint8_t *bits, size_t count)
{
	uint16_t crc = 0u;

	for (size_t index = 0u; index < count; index++) {
		bool feedback = ((crc >> 15u) & 1u) != bits[index];

		crc = (uint16_t)(crc << 1u);
		if (feedback) {
			crc ^= 0x1021u;
		}
	}
	return crc;
}

static uint8_t image_nibble(size_t position)
{
	uint8_t value = image[position / 2u];

	return (position % 2u) == 0u ? (uint8_t)(value >> 4u) : (uint8_t)(value & 0x0fu);
}

ZTEST(sdio_codec, test_command_frames_use_crc7)
{
	static const uint8_t cmd8[] = {0x48, 0x00, 0x00, 0x01, 0xaa};
	uint8_t frame[ZF_SDIO_COMMAND_SIZE];

	zassert_equal(0x43, zf_sdio_crc7(cmd8, sizeof(cmd8)));
	zf_sdio_build_command(0u, 0u, frame);
	zassert_equal(0x40, frame[0]);
	zassert_equal(0x95, frame[5]);
	zf_sdio_build_command(8u, 0x1aau, frame);
	zassert_mem_equal(cmd8, frame, sizeof(cmd8));
	zassert_equal(0x87, frame[5]);
}

ZTEST(sdio_codec, test_crc16_matches_xmodem)
{
	uint8_t ones[512];

	memset(ones, 0xff, sizeof(ones));
	zassert_equal(0x31c3, zf_sdio_crc16((const uint8_t *)"123456789", 9u));
	zassert_equal(0x7fa1, zf_sdio_crc16(ones, sizeof(ones)));
}

ZTEST(sdio_codec, test_short_response_checks_index_crc_and_end_bit)
{
	uint8_t frame[ZF_SDIO_SHORT_RESPONSE_SIZE] = {0x11, 0x00, 0x00, 0x09, 0x00};
	uint32_t response[4] = {0};

	frame[5] = (uint8_t)((zf_sdio_crc7(frame, 5u) << 1u) | 1u);
	zassert_true(zf_sdio_parse_response(ZF_SDIO_RESPONSE_SHORT, 17u, frame, response));
	zassert_equal(0x00000900u, response[0]);
	zassert_false(zf_sdio_parse_response(ZF_SDIO_RESPONSE_SHORT, 18u, frame, response));
	frame[5] &= 0xfeu;
	zassert_false(zf_sdio_parse_response(ZF_SDIO_RESPONSE_SHORT, 17u, frame, response));
	frame[5] |= 1u;
	frame[3] ^= 0x10u;
	zassert_false(zf_sdio_parse_response(ZF_SDIO_RESPONSE_SHORT, 17u, frame, response));
}

ZTEST(sdio_codec, test_ocr_response_skips_crc_but_checks_reserved_fields)
{
	uint8_t frame[ZF_SDIO_SHORT_RESPONSE_SIZE] = {0x3f, 0xc0, 0xff, 0x80, 0x00, 0xff};
	uint32_t response[4] = {0};

	zassert_true(zf_sdio_parse_response(ZF_SDIO_RESPONSE_OCR, 41u, frame, response));
	zassert_equal(0xc0ff8000u, response[0]);
	frame[5] = 0xfeu;
	zassert_false(zf_sdio_parse_response(ZF_SDIO_RESPONSE_OCR, 41u, frame, response));
}

ZTEST(sdio_codec, test_long_response_fills_words_most_significant_last)
{
	uint8_t frame[ZF_SDIO_LONG_RESPONSE_SIZE] = {0x3f};
	uint32_t response[4] = {0};

	for (uint8_t index = 1u; index < 16u; index++) {
		frame[index] = (uint8_t)(index * 17u);
	}
	frame[16] = (uint8_t)((zf_sdio_crc7(frame + 1u, 15u) << 1u) | 1u);
	zassert_true(zf_sdio_parse_response(ZF_SDIO_RESPONSE_LONG, 9u, frame, response));
	zassert_equal(0x11223344u, response[3]);
	zassert_equal(0x55667788u, response[2]);
	zassert_equal(0x99aabbccu, response[1]);
	zassert_equal(((uint32_t)0xddeeffu << 8u) | frame[16], response[0]);
	frame[8] ^= 1u;
	zassert_false(zf_sdio_parse_response(ZF_SDIO_RESPONSE_LONG, 9u, frame, response));
}

ZTEST(sdio_codec, test_image_sizes_cover_supported_shapes)
{
	zassert_equal(520u, zf_sdio_image_size(512u, 4u));
	zassert_equal(16u, zf_sdio_image_size(8u, 4u));
	zassert_equal(2056u, zf_sdio_image_size(512u, 1u));
	zassert_equal(40u, zf_sdio_image_size(8u, 1u));
	zassert_equal(0u, zf_sdio_image_size(6u, 4u));
	zassert_equal(0u, zf_sdio_image_size(0u, 1u));
	zassert_equal(0u, zf_sdio_image_size(516u, 4u));
	zassert_equal(0u, zf_sdio_image_size(512u, 8u));
}

ZTEST(sdio_codec, test_four_bit_image_carries_independent_lane_crcs)
{
	static uint8_t lanes[4][1024];
	uint16_t crc[4];

	zassert_true(zf_sdio_encode(block, 512u, 4u, image));
	zassert_mem_equal(block, image, 512u);
	for (size_t position = 0u; position < 1024u; position++) {
		for (uint8_t lane = 0u; lane < 4u; lane++) {
			lanes[lane][position] = (uint8_t)((image_nibble(position) >> lane) & 1u);
		}
	}
	for (uint8_t lane = 0u; lane < 4u; lane++) {
		crc[lane] = crc16_bits(lanes[lane], 1024u);
	}
	for (size_t bit = 0u; bit < 16u; bit++) {
		uint8_t expected = 0u;

		for (uint8_t lane = 0u; lane < 4u; lane++) {
			expected |= (uint8_t)(((crc[lane] >> (15u - bit)) & 1u) << lane);
		}
		zassert_equal(expected, image_nibble(1024u + bit));
	}
	zassert_true(zf_sdio_decode(image, decoded, 512u, 4u));
	zassert_mem_equal(block, decoded, 512u);
}

ZTEST(sdio_codec, test_four_bit_decode_rejects_payload_and_crc_corruption)
{
	zassert_true(zf_sdio_encode(block, 512u, 4u, image));
	image[100] ^= 0x04u;
	zassert_false(zf_sdio_decode(image, decoded, 512u, 4u));
	image[100] ^= 0x04u;
	image[519] ^= 0x80u;
	zassert_false(zf_sdio_decode(image, NULL, 512u, 4u));
	image[519] ^= 0x80u;
	zassert_true(zf_sdio_decode(image, NULL, 512u, 4u));
}

ZTEST(sdio_codec, test_one_bit_image_drives_dat0_only)
{
	static uint8_t bits[4096];
	uint16_t crc;

	zassert_true(zf_sdio_encode(block, 512u, 1u, image));
	for (size_t position = 0u; position < 4112u; position++) {
		zassert_equal(0x0e, image_nibble(position) & 0x0eu);
	}
	for (size_t position = 0u; position < 4096u; position++) {
		bits[position] = (uint8_t)((block[position / 8u] >> (7u - position % 8u)) & 1u);
		zassert_equal(bits[position], image_nibble(position) & 1u);
	}
	crc = crc16_bits(bits, 4096u);
	zassert_equal(crc, zf_sdio_crc16(block, 512u));
	for (size_t bit = 0u; bit < 16u; bit++) {
		zassert_equal((crc >> (15u - bit)) & 1u, image_nibble(4096u + bit) & 1u);
	}
	zassert_true(zf_sdio_decode(image, decoded, 512u, 1u));
	zassert_mem_equal(block, decoded, 512u);
}

ZTEST(sdio_codec, test_one_bit_decode_ignores_unused_lines_and_rejects_dat0_errors)
{
	zassert_true(zf_sdio_encode(block, 8u, 1u, image));
	image[3] &= 0x11u;
	zassert_true(zf_sdio_decode(image, decoded, 8u, 1u));
	zassert_mem_equal(block, decoded, 8u);
	image[3] ^= 0x10u;
	zassert_false(zf_sdio_decode(image, decoded, 8u, 1u));
}

ZTEST(sdio_codec, test_clock_plan_matches_rp2040_and_rp2350_limits)
{
	uint32_t ticks = 0u;
	uint32_t actual = 0u;

	zassert_true(zf_sdio_plan_clock(125000000u, 400000u, false, &ticks, &actual));
	zassert_equal(40192u, ticks);
	zassert_equal(398089u, actual);
	zassert_true(zf_sdio_plan_clock(125000000u, 25000000u, false, &ticks, &actual));
	zassert_equal(768u, ticks);
	zassert_equal(20833333u, actual);
	zassert_true(zf_sdio_plan_clock(125000000u, 50000000u, true, &ticks, &actual));
	zassert_equal(512u, ticks);
	zassert_equal(31250000u, actual);
	zassert_true(zf_sdio_plan_clock(150000000u, 50000000u, true, &ticks, &actual));
	zassert_equal(37500000u, actual);
	zassert_true(zf_sdio_plan_clock(150000000u, 25000000u, true, &ticks, &actual));
	zassert_equal(768u, ticks);
	zassert_equal(25000000u, actual);
}

ZTEST(sdio_codec, test_clock_plan_rejects_untimeable_requests)
{
	uint32_t ticks = 7u;
	uint32_t actual = 9u;

	zassert_false(zf_sdio_plan_clock(150000000u, 20000000u, true, &ticks, &actual));
	zassert_false(zf_sdio_plan_clock(150000000u, 26000000u, false, &ticks, &actual));
	zassert_false(zf_sdio_plan_clock(150000000u, 51000000u, true, &ticks, &actual));
	zassert_false(zf_sdio_plan_clock(0u, 400000u, false, &ticks, &actual));
	zassert_false(zf_sdio_plan_clock(150000000u, 0u, false, &ticks, &actual));
	/* 150 MHz at 10 Hz needs ~1.92e9 ticks: beyond the 24-bit PIO range is a rejection, not a clamp. */
	zassert_false(zf_sdio_plan_clock(150000000u, 10u, false, &ticks, &actual));
	zassert_false(zf_sdio_plan_clock(125000000u, 400000u, false, NULL, &actual));
	zassert_false(zf_sdio_plan_clock(125000000u, 400000u, false, &ticks, NULL));
	/* Rejections never write the outputs. */
	zassert_equal(7u, ticks);
	zassert_equal(9u, actual);
}

ZTEST(sdio_codec, test_response_shapes_and_null_buffer_guards)
{
	uint32_t response[4] = {0};
	uint8_t block[8] = {0};
	uint8_t image[64] = {0};

	/* NONE is the no-reply command: it succeeds without touching a frame; unknown shapes fail closed. */
	zassert_true(zf_sdio_parse_response(ZF_SDIO_RESPONSE_NONE, 0u, NULL, response));
	zassert_false(zf_sdio_parse_response((zf_sdio_response_t)4, 0u, NULL, response));
	zassert_false(zf_sdio_encode(NULL, sizeof(block), 1u, image));
	zassert_false(zf_sdio_encode(block, sizeof(block), 1u, NULL));
	zassert_false(zf_sdio_decode(NULL, block, sizeof(block), 1u));
}
