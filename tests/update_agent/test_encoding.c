/*
 * The two encodings that the Zephyr providers use and that need no Zephyr facility: the attempt
 * record as the record provider stores it (row U2: a format version, a sequence number and a
 * CRC-32 of its own), and the conversion of the image's ECDSA P-256 signature entry from its DER
 * form (a SEQUENCE of two INTEGERs, as MCUboot parses it) to the raw r and s that PSA Crypto takes.
 */
#include "harness.h"

#include "update_agent_der.h"
#include "update_agent_record_codec.h"

#include <string.h>

static crux_image_attempt_t sample_attempt(void)
{
    crux_image_attempt_t attempt = {0};
    attempt.slot = 1;
    attempt.version.major = 2;
    attempt.version.minor = 3;
    attempt.version.revision = 0x1234;
    attempt.version.build = 0xA1B2C3D4u;
    attempt.requested = true;
    return attempt;
}

static bool attempts_equal(const crux_image_attempt_t *a, const crux_image_attempt_t *b)
{
    return a->slot == b->slot && a->version.major == b->version.major &&
           a->version.minor == b->version.minor && a->version.revision == b->version.revision &&
           a->version.build == b->version.build && a->requested == b->requested;
}

static void crc_check_value(void)
{
    CASE("crc32: the standard check value of CRC-32/ISO-HDLC");
    static const uint8_t text[] = "123456789";
    CHECK_INT(0xCBF43926u, update_record_crc32(text, 9));
    CHECK_INT(0x00000000u, update_record_crc32(text, 0));
}

static void record_round_trip(void)
{
    CASE("record: encode then decode returns the attempt and the sequence");
    uint8_t bytes[UPDATE_RECORD_ENCODED_SIZE];
    crux_image_attempt_t in = sample_attempt();
    update_record_encode(&in, 0x01020304u, bytes);
    CHECK_INT(UPDATE_RECORD_FORMAT, bytes[0]);

    crux_image_attempt_t out = {0};
    uint32_t sequence = 0;
    CHECK(update_record_decode(bytes, sizeof(bytes), &out, &sequence));
    CHECK(attempts_equal(&in, &out));
    CHECK_INT(0x01020304u, sequence);

    CASE("record: requested false and slot 0 round-trip too");
    in.slot = 0;
    in.requested = false;
    update_record_encode(&in, 0, bytes);
    CHECK(update_record_decode(bytes, sizeof(bytes), &out, &sequence));
    CHECK(attempts_equal(&in, &out));
    CHECK_INT(0, sequence);
}

static void record_rejects(void)
{
    uint8_t good[UPDATE_RECORD_ENCODED_SIZE];
    uint8_t bytes[UPDATE_RECORD_ENCODED_SIZE];
    crux_image_attempt_t attempt = sample_attempt();
    crux_image_attempt_t out = {0};
    uint32_t sequence = 0;
    update_record_encode(&attempt, 7, good);

    CASE("record: a wrong length is not a record");
    CHECK(!update_record_decode(good, sizeof(good) - 1u, &out, &sequence));
    CHECK(!update_record_decode(good, 0, &out, &sequence));

    CASE("record: every single-bit flip is rejected (CRC-32 or a field check)");
    unsigned accepted = 0;
    for (size_t byte = 0; byte < sizeof(good); byte++) {
        for (unsigned bit = 0; bit < 8u; bit++) {
            memcpy(bytes, good, sizeof(bytes));
            bytes[byte] ^= (uint8_t)(1u << bit);
            if (update_record_decode(bytes, sizeof(bytes), &out, &sequence)) {
                accepted++;
            }
        }
    }
    CHECK_INT(0, accepted);

    CASE("record: a torn store (a prefix written over the erased value) is rejected");
    for (size_t written = 0; written < sizeof(good); written++) {
        memset(bytes, 0xFF, sizeof(bytes));
        memcpy(bytes, good, written);
        CHECK(!update_record_decode(bytes, sizeof(bytes), &out, &sequence));
    }

    CASE("record: a field outside its range is rejected even with a matching CRC");
    static const size_t field[] = {0, 1, 2, 7};
    static const uint8_t value[] = {2, 2, 2, 1}; /* format 2, slot 2, requested 2, reserved 1 */
    for (size_t i = 0; i < sizeof(field) / sizeof(field[0]); i++) {
        memcpy(bytes, good, sizeof(bytes));
        bytes[field[i]] = value[i];
        uint32_t crc = update_record_crc32(bytes, UPDATE_RECORD_ENCODED_SIZE - 4u);
        bytes[16] = (uint8_t)crc;
        bytes[17] = (uint8_t)(crc >> 8);
        bytes[18] = (uint8_t)(crc >> 16);
        bytes[19] = (uint8_t)(crc >> 24);
        CHECK(!update_record_decode(bytes, sizeof(bytes), &out, &sequence));
    }
}

/* Builds a DER Ecdsa-Sig-Value from two 32-byte big-endian integers, minimally encoded. */
static size_t der_build(const uint8_t r[32], const uint8_t s[32], uint8_t *out)
{
    size_t at = 2;
    const uint8_t *parts[2] = {r, s};
    for (size_t p = 0; p < 2; p++) {
        size_t skip = 0;
        while (skip < 31u && parts[p][skip] == 0) {
            skip++;
        }
        bool pad = (parts[p][skip] & 0x80u) != 0;
        size_t length = 32u - skip + (pad ? 1u : 0u);
        out[at++] = 0x02;
        out[at++] = (uint8_t)length;
        if (pad) {
            out[at++] = 0x00;
        }
        memcpy(&out[at], &parts[p][skip], 32u - skip);
        at += 32u - skip;
    }
    out[0] = 0x30;
    out[1] = (uint8_t)(at - 2u);
    return at;
}

static void der_accepts(void)
{
    uint8_t r[32];
    uint8_t s[32];
    uint8_t der[80] = {0};
    uint8_t raw[UPDATE_ECDSA_P256_RAW_SIZE];

    CASE("der: integers with the high bit set carry a leading zero and convert");
    memset(r, 0x80, sizeof(r));
    memset(s, 0xFE, sizeof(s));
    size_t length = der_build(r, s, der);
    CHECK_INT(72, length);
    CHECK(update_ecdsa_der_to_raw(der, length, raw));
    CHECK(memcmp(raw, r, 32) == 0);
    CHECK(memcmp(&raw[32], s, 32) == 0);

    CASE("der: short integers are left-padded with zeros");
    memset(r, 0, sizeof(r));
    r[31] = 0x05;
    memset(s, 0, sizeof(s));
    s[2] = 0x7F;
    s[31] = 0x01;
    length = der_build(r, s, der);
    CHECK(update_ecdsa_der_to_raw(der, length, raw));
    CHECK(memcmp(raw, r, 32) == 0);
    CHECK(memcmp(&raw[32], s, 32) == 0);
}

static void der_rejects(void)
{
    uint8_t r[32];
    uint8_t s[32];
    uint8_t der[80] = {0};
    uint8_t bad[80] = {0};
    uint8_t raw[UPDATE_ECDSA_P256_RAW_SIZE];
    memset(r, 0x11, sizeof(r));
    memset(s, 0x22, sizeof(s));
    size_t length = der_build(r, s, der);
    CHECK(update_ecdsa_der_to_raw(der, length, raw));

    CASE("der: a truncated or extended signature is refused");
    for (size_t n = 0; n < length; n++) {
        CHECK(!update_ecdsa_der_to_raw(der, n, raw));
    }
    memcpy(bad, der, length);
    bad[length] = 0;
    CHECK(!update_ecdsa_der_to_raw(bad, length + 1u, raw));

    CASE("der: a wrong sequence or integer tag is refused");
    memcpy(bad, der, length);
    bad[0] = 0x31;
    CHECK(!update_ecdsa_der_to_raw(bad, length, raw));
    memcpy(bad, der, length);
    bad[2] = 0x03;
    CHECK(!update_ecdsa_der_to_raw(bad, length, raw));

    CASE("der: a sequence length that does not match is refused");
    memcpy(bad, der, length);
    bad[1] = (uint8_t)(bad[1] - 1u);
    CHECK(!update_ecdsa_der_to_raw(bad, length, raw));

    CASE("der: a long-form length is refused (never needed for P-256)");
    memcpy(bad, der, length);
    bad[1] = 0x81;
    CHECK(!update_ecdsa_der_to_raw(bad, length, raw));

    CASE("der: a negative integer is refused");
    uint8_t negative[] = {0x30, 0x06, 0x02, 0x01, 0x80, 0x02, 0x01, 0x01};
    CHECK(!update_ecdsa_der_to_raw(negative, sizeof(negative), raw));

    CASE("der: a non-minimal leading zero is refused");
    uint8_t padded[] = {0x30, 0x07, 0x02, 0x02, 0x00, 0x01, 0x02, 0x01, 0x01};
    CHECK(!update_ecdsa_der_to_raw(padded, sizeof(padded), raw));

    CASE("der: a zero-length integer is refused");
    uint8_t empty[] = {0x30, 0x05, 0x02, 0x00, 0x02, 0x01, 0x01};
    CHECK(!update_ecdsa_der_to_raw(empty, sizeof(empty), raw));

    CASE("der: an integer longer than 32 bytes is refused");
    uint8_t wide[2 + 2 + 33 + 3];
    wide[0] = 0x30;
    wide[1] = (uint8_t)(sizeof(wide) - 2u);
    wide[2] = 0x02;
    wide[3] = 33;
    memset(&wide[4], 0x01, 33); /* 33 bytes with no high bit: too large for P-256 */
    wide[37] = 0x02;
    wide[38] = 0x01;
    wide[39] = 0x01;
    CHECK(!update_ecdsa_der_to_raw(wide, sizeof(wide), raw));

    CASE("der: a zero r or s is refused");
    uint8_t zero[] = {0x30, 0x06, 0x02, 0x01, 0x00, 0x02, 0x01, 0x01};
    CHECK(!update_ecdsa_der_to_raw(zero, sizeof(zero), raw));
}

int main(void)
{
    crc_check_value();
    record_round_trip();
    record_rejects();
    der_accepts();
    der_rejects();
    return harness_finish("UpdateAgent.encoding");
}
