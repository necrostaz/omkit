/* Host test of Bloom's and Halation's requests (src/core/include/omk_fxbh.h): the words of every request for a set of
 * settings - the defaults at strengths 1, 3 and 5, other white balances, no tail, no ceiling, the limits' edges - against
 * the words the PC's model of the same integer plan computed (the tables below, generated); each refusal and its code;
 * the integer helpers against a 64-bit host reference; the gaussian's weights' sum and range. Prints "ok", or what
 * failed. */
#include <stdio.h>
#include "omk_types.h"
#include "omk_fxbh.h"

static int failed;

static void check(int ok, const char *what, const char *name)
{
    if (!ok) {
        fprintf(stderr, "%s: %s\n", name, what);
        failed = 1;
    }
}

typedef struct {
    u32 prog;
    u32 w[FXBH_WORDS];
} fxbh_case_req;

typedef struct {
    const char *name;
    u32 halation;
    fxbh_set set;
    u32 strength;
    fxbh_shot shot;
    u32 m_in, m_out, scratch, n;
    fxbh_case_req req[FXBH_REQS];
} fxbh_case;

typedef struct {
    const char *name;
    u32 halation;
    fxbh_set set;
    u32 strength;
    fxbh_shot shot;
    u32 m_in, m_out, scratch;
    int code;
} fxbh_refusal;

/* GENERATED: the expected words of the requests, by the PC's model of the same integer plan */
static const fxbh_case fxbh_cases[] = {
    {"bloom_s1", 0, {120, 350, 256, 4, 120, 600, 750, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 1,
     {256, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, 6,
     {
      {FXBH_FXD, {
        0x2c000000u, 0x2c26eb00u, 0x2c4dd600u, 0x2c74c100u, 0x00000a40u, 0x0026c200u, 0x00000029u, 0x0000000cu,
        0x2d380000u, 0x0002dc00u, 0x00000300u, 0x000000f4u, 0x0000079au, 0x00000b34u, 0x00000b34u, 0x000008ceu,
        0x00000e7fu, 0x000018ffu, 0x000018ffu, 0x000011ffu, 0x00001ffeu, 0x00003bfcu, 0x00003bfcu, 0x00002953u,
        0x00000200u, 0x00000400u, 0x00000400u, 0x000002abu, 0x00008000u, 0x00004000u, 0x00004000u, 0x00008000u,
        0x00000000u, 0x00000004u,
      }},
      {FXBH_FXD, {
        0x2d380000u, 0x2d3adc00u, 0x2d3adc00u, 0x2d3db800u, 0x00000300u, 0x0002d000u, 0x0000000cu, 0x00000003u,
        0x2d409400u, 0x00002dc0u, 0x000000c0u, 0x0000003du, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
        0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu,
        0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00004000u, 0x00002000u, 0x00002000u, 0x00004000u,
        0x00000002u, 0x00000000u,
      }},
      {FXBH_FXG, {
        0x2d409400u, 0x2d40c1c0u, 0x2d40ef80u, 0x00000003u, 0x000000c0u, 0x0000003du, 0x00000003u, 0x00000012u,
        0x0003ffffu, 0x00000003u, 0x00000974u, 0x00000950u, 0x000008d9u, 0x00000820u, 0x00000736u, 0x0000062fu,
        0x00000520u, 0x0000041bu, 0x0000032eu, 0x00000261u, 0x000001b8u, 0x00000134u, 0x000000d0u, 0x00000088u,
        0x00000056u, 0x00000034u,
      }},
      {FXBH_FXG, {
        0x2d380000u, 0x2d3adc00u, 0x2d3db800u, 0x00000003u, 0x00000300u, 0x000000f3u, 0x0000000bu, 0x00000008u,
        0x000000ffu, 0x00000002u, 0x000009a8u, 0x0000097eu, 0x00000900u, 0x0000083cu, 0x00000745u, 0x00000632u,
        0x00000518u, 0x0000040bu, 0x00000319u, 0x0000024au, 0x000001a2u, 0x00000120u, 0x000000bfu, 0x0000007bu,
        0x0000004cu, 0x0000002du,
      }},
      {FXBH_FXU, {
        0x00000003u, 0x0000000du, 0x000000c0u, 0x00002d00u, 0x00000000u, 0x0000003du, 0x00000003u, 0x0000000bu,
        0x00000300u, 0x00000000u, 0xfffdffffu, 0x00000000u, 0x2d380000u, 0x2d380000u, 0x2d409400u, 0x00006000u,
        0x2d3adc00u, 0x2d3adc00u, 0x2d40c1c0u, 0x00006000u, 0x2d3db800u, 0x2d3db800u, 0x2d40ef80u, 0x00006000u,
        0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
      }},
      {FXBH_FXU, {
        0x00000004u, 0x0000000fu, 0x00000300u, 0x0002d600u, 0x00000000u, 0x000000f3u, 0x0000000bu, 0x00000029u,
        0x00000a40u, 0x00000000u, 0xffffff7fu, 0x00000000u, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, 0x000000a4u,
        0x2c26eb00u, 0x2cc2eb00u, 0x2d3adc00u, 0x000000a4u, 0x2c4dd600u, 0x2ce9d600u, 0x2d3adc00u, 0x000000a4u,
        0x2c74c100u, 0x2d10c100u, 0x2d3db800u, 0x000000a4u,
      }},
     }},
    {"bloom_s3", 0, {120, 350, 256, 4, 120, 600, 750, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 3,
     {256, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, 6,
     {
      {FXBH_FXD, {
        0x2c000000u, 0x2c26eb00u, 0x2c4dd600u, 0x2c74c100u, 0x00000a40u, 0x0026c200u, 0x00000029u, 0x0000000cu,
        0x2d380000u, 0x0002dc00u, 0x00000300u, 0x000000f4u, 0x0000079au, 0x00000b34u, 0x00000b34u, 0x000008ceu,
        0x00000e7fu, 0x000018ffu, 0x000018ffu, 0x000011ffu, 0x00001ffeu, 0x00003bfcu, 0x00003bfcu, 0x00002953u,
        0x00000200u, 0x00000400u, 0x00000400u, 0x000002abu, 0x00008000u, 0x00004000u, 0x00004000u, 0x00008000u,
        0x00000000u, 0x00000004u,
      }},
      {FXBH_FXD, {
        0x2d380000u, 0x2d3adc00u, 0x2d3adc00u, 0x2d3db800u, 0x00000300u, 0x0002d000u, 0x0000000cu, 0x00000003u,
        0x2d409400u, 0x00002dc0u, 0x000000c0u, 0x0000003du, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
        0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu,
        0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00004000u, 0x00002000u, 0x00002000u, 0x00004000u,
        0x00000002u, 0x00000000u,
      }},
      {FXBH_FXG, {
        0x2d409400u, 0x2d40c1c0u, 0x2d40ef80u, 0x00000003u, 0x000000c0u, 0x0000003du, 0x00000003u, 0x00000012u,
        0x0003ffffu, 0x00000003u, 0x00000974u, 0x00000950u, 0x000008d9u, 0x00000820u, 0x00000736u, 0x0000062fu,
        0x00000520u, 0x0000041bu, 0x0000032eu, 0x00000261u, 0x000001b8u, 0x00000134u, 0x000000d0u, 0x00000088u,
        0x00000056u, 0x00000034u,
      }},
      {FXBH_FXG, {
        0x2d380000u, 0x2d3adc00u, 0x2d3db800u, 0x00000003u, 0x00000300u, 0x000000f3u, 0x0000000bu, 0x00000008u,
        0x000000ffu, 0x00000002u, 0x000009a8u, 0x0000097eu, 0x00000900u, 0x0000083cu, 0x00000745u, 0x00000632u,
        0x00000518u, 0x0000040bu, 0x00000319u, 0x0000024au, 0x000001a2u, 0x00000120u, 0x000000bfu, 0x0000007bu,
        0x0000004cu, 0x0000002du,
      }},
      {FXBH_FXU, {
        0x00000003u, 0x0000000du, 0x000000c0u, 0x00002d00u, 0x00000000u, 0x0000003du, 0x00000003u, 0x0000000bu,
        0x00000300u, 0x00000000u, 0xfffdffffu, 0x00000000u, 0x2d380000u, 0x2d380000u, 0x2d409400u, 0x00006000u,
        0x2d3adc00u, 0x2d3adc00u, 0x2d40c1c0u, 0x00006000u, 0x2d3db800u, 0x2d3db800u, 0x2d40ef80u, 0x00006000u,
        0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
      }},
      {FXBH_FXU, {
        0x00000004u, 0x0000000fu, 0x00000300u, 0x0002d600u, 0x00000000u, 0x000000f3u, 0x0000000bu, 0x00000029u,
        0x00000a40u, 0x00000000u, 0xffffff7fu, 0x00000000u, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, 0x00000152u,
        0x2c26eb00u, 0x2cc2eb00u, 0x2d3adc00u, 0x00000152u, 0x2c4dd600u, 0x2ce9d600u, 0x2d3adc00u, 0x00000152u,
        0x2c74c100u, 0x2d10c100u, 0x2d3db800u, 0x00000152u,
      }},
     }},
    {"bloom_s5", 0, {120, 350, 256, 4, 120, 600, 750, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 5,
     {256, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, 6,
     {
      {FXBH_FXD, {
        0x2c000000u, 0x2c26eb00u, 0x2c4dd600u, 0x2c74c100u, 0x00000a40u, 0x0026c200u, 0x00000029u, 0x0000000cu,
        0x2d380000u, 0x0002dc00u, 0x00000300u, 0x000000f4u, 0x0000079au, 0x00000b34u, 0x00000b34u, 0x000008ceu,
        0x00000e7fu, 0x000018ffu, 0x000018ffu, 0x000011ffu, 0x00001ffeu, 0x00003bfcu, 0x00003bfcu, 0x00002953u,
        0x00000200u, 0x00000400u, 0x00000400u, 0x000002abu, 0x00008000u, 0x00004000u, 0x00004000u, 0x00008000u,
        0x00000000u, 0x00000004u,
      }},
      {FXBH_FXD, {
        0x2d380000u, 0x2d3adc00u, 0x2d3adc00u, 0x2d3db800u, 0x00000300u, 0x0002d000u, 0x0000000cu, 0x00000003u,
        0x2d409400u, 0x00002dc0u, 0x000000c0u, 0x0000003du, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
        0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu,
        0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00004000u, 0x00002000u, 0x00002000u, 0x00004000u,
        0x00000002u, 0x00000000u,
      }},
      {FXBH_FXG, {
        0x2d409400u, 0x2d40c1c0u, 0x2d40ef80u, 0x00000003u, 0x000000c0u, 0x0000003du, 0x00000003u, 0x00000012u,
        0x0003ffffu, 0x00000003u, 0x00000974u, 0x00000950u, 0x000008d9u, 0x00000820u, 0x00000736u, 0x0000062fu,
        0x00000520u, 0x0000041bu, 0x0000032eu, 0x00000261u, 0x000001b8u, 0x00000134u, 0x000000d0u, 0x00000088u,
        0x00000056u, 0x00000034u,
      }},
      {FXBH_FXG, {
        0x2d380000u, 0x2d3adc00u, 0x2d3db800u, 0x00000003u, 0x00000300u, 0x000000f3u, 0x0000000bu, 0x00000008u,
        0x000000ffu, 0x00000002u, 0x000009a8u, 0x0000097eu, 0x00000900u, 0x0000083cu, 0x00000745u, 0x00000632u,
        0x00000518u, 0x0000040bu, 0x00000319u, 0x0000024au, 0x000001a2u, 0x00000120u, 0x000000bfu, 0x0000007bu,
        0x0000004cu, 0x0000002du,
      }},
      {FXBH_FXU, {
        0x00000003u, 0x0000000du, 0x000000c0u, 0x00002d00u, 0x00000000u, 0x0000003du, 0x00000003u, 0x0000000bu,
        0x00000300u, 0x00000000u, 0xfffdffffu, 0x00000000u, 0x2d380000u, 0x2d380000u, 0x2d409400u, 0x00006000u,
        0x2d3adc00u, 0x2d3adc00u, 0x2d40c1c0u, 0x00006000u, 0x2d3db800u, 0x2d3db800u, 0x2d40ef80u, 0x00006000u,
        0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
      }},
      {FXBH_FXU, {
        0x00000004u, 0x0000000fu, 0x00000300u, 0x0002d600u, 0x00000000u, 0x000000f3u, 0x0000000bu, 0x00000029u,
        0x00000a40u, 0x00000000u, 0xffffff7fu, 0x00000000u, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, 0x00000252u,
        0x2c26eb00u, 0x2cc2eb00u, 0x2d3adc00u, 0x00000252u, 0x2c4dd600u, 0x2ce9d600u, 0x2d3adc00u, 0x00000252u,
        0x2c74c100u, 0x2d10c100u, 0x2d3db800u, 0x00000252u,
      }},
     }},
    {"bloom_wb", 0, {120, 350, 256, 4, 120, 600, 750, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 3,
     {254, 4095, 301, 215}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, 6,
     {
      {FXBH_FXD, {
        0x2c000000u, 0x2c26eb00u, 0x2c4dd600u, 0x2c74c100u, 0x00000a40u, 0x0026c200u, 0x00000029u, 0x0000000cu,
        0x2d380000u, 0x0002dc00u, 0x00000300u, 0x000000f4u, 0x00000709u, 0x00000b2cu, 0x00000b2cu, 0x00000842u,
        0x00000ce7u, 0x000018f9u, 0x000018f9u, 0x00001079u, 0x00001bcau, 0x00003bfcu, 0x00003bfcu, 0x00002551u,
        0x000001b3u, 0x00000400u, 0x00000400u, 0x00000262u, 0x00008000u, 0x00004000u, 0x00004000u, 0x00008000u,
        0x00000000u, 0x00000004u,
      }},
      {FXBH_FXD, {
        0x2d380000u, 0x2d3adc00u, 0x2d3adc00u, 0x2d3db800u, 0x00000300u, 0x0002d000u, 0x0000000cu, 0x00000003u,
        0x2d409400u, 0x00002dc0u, 0x000000c0u, 0x0000003du, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
        0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu,
        0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00004000u, 0x00002000u, 0x00002000u, 0x00004000u,
        0x00000002u, 0x00000000u,
      }},
      {FXBH_FXG, {
        0x2d409400u, 0x2d40c1c0u, 0x2d40ef80u, 0x00000003u, 0x000000c0u, 0x0000003du, 0x00000003u, 0x00000012u,
        0x0003ffffu, 0x00000003u, 0x00000974u, 0x00000950u, 0x000008d9u, 0x00000820u, 0x00000736u, 0x0000062fu,
        0x00000520u, 0x0000041bu, 0x0000032eu, 0x00000261u, 0x000001b8u, 0x00000134u, 0x000000d0u, 0x00000088u,
        0x00000056u, 0x00000034u,
      }},
      {FXBH_FXG, {
        0x2d380000u, 0x2d3adc00u, 0x2d3db800u, 0x00000003u, 0x00000300u, 0x000000f3u, 0x0000000bu, 0x00000008u,
        0x000000ffu, 0x00000002u, 0x000009a8u, 0x0000097eu, 0x00000900u, 0x0000083cu, 0x00000745u, 0x00000632u,
        0x00000518u, 0x0000040bu, 0x00000319u, 0x0000024au, 0x000001a2u, 0x00000120u, 0x000000bfu, 0x0000007bu,
        0x0000004cu, 0x0000002du,
      }},
      {FXBH_FXU, {
        0x00000003u, 0x0000000du, 0x000000c0u, 0x00002d00u, 0x00000000u, 0x0000003du, 0x00000003u, 0x0000000bu,
        0x00000300u, 0x00000000u, 0xfffdffffu, 0x00000000u, 0x2d380000u, 0x2d380000u, 0x2d409400u, 0x00006000u,
        0x2d3adc00u, 0x2d3adc00u, 0x2d40c1c0u, 0x00006000u, 0x2d3db800u, 0x2d3db800u, 0x2d40ef80u, 0x00006000u,
        0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
      }},
      {FXBH_FXU, {
        0x00000004u, 0x0000000fu, 0x00000300u, 0x0002d600u, 0x00000000u, 0x000000f3u, 0x0000000bu, 0x00000029u,
        0x00000a40u, 0x00000000u, 0xffffff7fu, 0x00000000u, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, 0x00000152u,
        0x2c26eb00u, 0x2cc2eb00u, 0x2d3adc00u, 0x00000152u, 0x2c4dd600u, 0x2ce9d600u, 0x2d3adc00u, 0x00000152u,
        0x2c74c100u, 0x2d10c100u, 0x2d3db800u, 0x00000152u,
      }},
     }},
    {"bloom_notail", 0, {120, 350, 256, 4, 60, 600, 0, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 4,
     {254, 4095, 301, 215}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, 3,
     {
      {FXBH_FXD, {
        0x2c000000u, 0x2c26eb00u, 0x2c4dd600u, 0x2c74c100u, 0x00000a40u, 0x0026c200u, 0x00000029u, 0x0000000cu,
        0x2d380000u, 0x0002dc00u, 0x00000300u, 0x000000f4u, 0x00000709u, 0x00000b2cu, 0x00000b2cu, 0x00000842u,
        0x00000ce7u, 0x000018f9u, 0x000018f9u, 0x00001079u, 0x00001bcau, 0x00003bfcu, 0x00003bfcu, 0x00002551u,
        0x000001b3u, 0x00000400u, 0x00000400u, 0x00000262u, 0x00008000u, 0x00004000u, 0x00004000u, 0x00008000u,
        0x00000000u, 0x00000004u,
      }},
      {FXBH_FXG, {
        0x2d380000u, 0x2d3adc00u, 0x2d3db800u, 0x00000003u, 0x00000300u, 0x000000f3u, 0x0000000bu, 0x00000008u,
        0x000000ffu, 0x00000001u, 0x00000d9eu, 0x00000d24u, 0x00000bd0u, 0x000009e3u, 0x000007b6u, 0x00000599u,
        0x000003c9u, 0x00000263u, 0x00000166u, 0x000000c4u, 0x00000064u, 0x0000002fu, 0x00000015u, 0x00000009u,
        0x00000003u, 0x00000001u,
      }},
      {FXBH_FXU, {
        0x00000004u, 0x0000000fu, 0x00000300u, 0x0002d600u, 0x00000000u, 0x000000f3u, 0x0000000bu, 0x00000029u,
        0x00000a40u, 0x00000000u, 0xffffff7fu, 0x00000000u, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, 0x0000070au,
        0x2c26eb00u, 0x2cc2eb00u, 0x2d3adc00u, 0x0000070au, 0x2c4dd600u, 0x2ce9d600u, 0x2d3adc00u, 0x0000070au,
        0x2c74c100u, 0x2d10c100u, 0x2d3db800u, 0x0000070au,
      }},
     }},
    {"bloom_nocap", 0, {120, 0, 256, 4, 190, 300, 750, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 2,
     {64, 1023, 150, 470}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, 6,
     {
      {FXBH_FXD, {
        0x2c000000u, 0x2c26eb00u, 0x2c4dd600u, 0x2c74c100u, 0x00000a40u, 0x0026c200u, 0x00000029u, 0x0000000cu,
        0x2d380000u, 0x0002dc00u, 0x00000300u, 0x000000f4u, 0x00000289u, 0x000002ccu, 0x000002ccu, 0x0000017eu,
        0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x00000a60u, 0x00000bfcu, 0x00000bfcu, 0x000003feu,
        0x0000036au, 0x00000400u, 0x00000400u, 0x00000117u, 0x00008000u, 0x00004000u, 0x00004000u, 0x00008000u,
        0x00000000u, 0x00000004u,
      }},
      {FXBH_FXD, {
        0x2d380000u, 0x2d3adc00u, 0x2d3adc00u, 0x2d3db800u, 0x00000300u, 0x0002d000u, 0x0000000cu, 0x00000003u,
        0x2d409400u, 0x00002dc0u, 0x000000c0u, 0x0000003du, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
        0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu,
        0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00004000u, 0x00002000u, 0x00002000u, 0x00004000u,
        0x00000002u, 0x00000000u,
      }},
      {FXBH_FXG, {
        0x2d409400u, 0x2d40c1c0u, 0x2d40ef80u, 0x00000003u, 0x000000c0u, 0x0000003du, 0x00000003u, 0x00000012u,
        0x0003ffffu, 0x00000001u, 0x00000ae6u, 0x00000aa9u, 0x000009f5u, 0x000008e2u, 0x00000794u, 0x0000062cu,
        0x000004ceu, 0x00000393u, 0x0000028bu, 0x000001bau, 0x0000011fu, 0x000000b2u, 0x00000069u, 0x0000003cu,
        0x00000020u, 0x00000011u,
      }},
      {FXBH_FXG, {
        0x2d380000u, 0x2d3adc00u, 0x2d3db800u, 0x00000003u, 0x00000300u, 0x000000f3u, 0x0000000bu, 0x00000008u,
        0x000000ffu, 0x00000004u, 0x000008b2u, 0x0000088eu, 0x00000833u, 0x000007a3u, 0x000006ebu, 0x00000616u,
        0x00000535u, 0x00000455u, 0x00000380u, 0x000002c0u, 0x0000021au, 0x0000018fu, 0x00000120u, 0x000000cau,
        0x0000008au, 0x0000005bu,
      }},
      {FXBH_FXU, {
        0x00000003u, 0x0000000du, 0x000000c0u, 0x00002d00u, 0x00000000u, 0x0000003du, 0x00000003u, 0x0000000bu,
        0x00000300u, 0x00000000u, 0xfffdffffu, 0x00000000u, 0x2d380000u, 0x2d380000u, 0x2d409400u, 0x00006000u,
        0x2d3adc00u, 0x2d3adc00u, 0x2d40c1c0u, 0x00006000u, 0x2d3db800u, 0x2d3db800u, 0x2d40ef80u, 0x00006000u,
        0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
      }},
      {FXBH_FXU, {
        0x00000004u, 0x0000000fu, 0x00000300u, 0x0002d600u, 0x00000000u, 0x000000f3u, 0x0000000bu, 0x00000029u,
        0x00000a40u, 0x00000000u, 0xffffff7fu, 0x00000000u, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, 0x000000ecu,
        0x2c26eb00u, 0x2cc2eb00u, 0x2d3adc00u, 0x000000ecu, 0x2c4dd600u, 0x2ce9d600u, 0x2d3adc00u, 0x000000ecu,
        0x2c74c100u, 0x2d10c100u, 0x2d3db800u, 0x000000ecu,
      }},
     }},
    {"hal_s1", 1, {600, 0, 256, 8, 45, 0, 0, {1000, 600, 350}, {190, 540, 970, 2000, 3400}}, 1,
     {256, 4095, 256, 192}, 0x2c9c0000u, 0x2c9c0000u, 0x2d380000u, 3,
     {
      {FXBH_FXD, {
        0x2c9c0000u, 0x2cc2eb00u, 0x2ce9d600u, 0x2d10c100u, 0x00000a40u, 0x0026c200u, 0x00000029u, 0x0000000cu,
        0x2d380000u, 0x0002dc00u, 0x00000300u, 0x000000f4u, 0x0000ffffu, 0x000027fcu, 0x000027fcu, 0x0000ffffu,
        0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x00001ffeu, 0x00003bfcu, 0x00003bfcu, 0x00002953u,
        0x00000200u, 0x00000400u, 0x00000400u, 0x000002abu, 0x00008000u, 0x00004000u, 0x00004000u, 0x00008000u,
        0x00000001u, 0x00000008u,
      }},
      {FXBH_FXG, {
        0x2d3adc00u, 0x00000000u, 0x00000000u, 0x00000001u, 0x00000300u, 0x000000f3u, 0x0000000bu, 0x00000008u,
        0x000000ffu, 0x00000001u, 0x00001228u, 0x0000110bu, 0x00000e1au, 0x00000a47u, 0x0000069bu, 0x000003bdu,
        0x000001deu, 0x000000d2u, 0x00000051u, 0x0000001cu, 0x00000008u, 0x00000002u, 0x00000001u, 0x00000000u,
        0x00000000u, 0x00000000u,
      }},
      {FXBH_FXU, {
        0x00000004u, 0x0000000fu, 0x00000300u, 0x0002d600u, 0x00000000u, 0x000000f3u, 0x0000000bu, 0x00000029u,
        0x00000a40u, 0x00000000u, 0xffffff7fu, 0x00000000u, 0x2c9c0000u, 0x2c9c0000u, 0x2d3adc00u, 0x0000004eu,
        0x2cc2eb00u, 0x2cc2eb00u, 0x2d3adc00u, 0x0000005du, 0x2ce9d600u, 0x2ce9d600u, 0x2d3adc00u, 0x0000005du,
        0x2d10c100u, 0x2d10c100u, 0x2d3adc00u, 0x00000024u,
      }},
     }},
    {"hal_s3", 1, {600, 0, 256, 8, 45, 0, 0, {1000, 600, 350}, {190, 540, 970, 2000, 3400}}, 3,
     {256, 4095, 256, 192}, 0x2c9c0000u, 0x2c9c0000u, 0x2d380000u, 3,
     {
      {FXBH_FXD, {
        0x2c9c0000u, 0x2cc2eb00u, 0x2ce9d600u, 0x2d10c100u, 0x00000a40u, 0x0026c200u, 0x00000029u, 0x0000000cu,
        0x2d380000u, 0x0002dc00u, 0x00000300u, 0x000000f4u, 0x0000ffffu, 0x000027fcu, 0x000027fcu, 0x0000ffffu,
        0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x00001ffeu, 0x00003bfcu, 0x00003bfcu, 0x00002953u,
        0x00000200u, 0x00000400u, 0x00000400u, 0x000002abu, 0x00008000u, 0x00004000u, 0x00004000u, 0x00008000u,
        0x00000001u, 0x00000008u,
      }},
      {FXBH_FXG, {
        0x2d3adc00u, 0x00000000u, 0x00000000u, 0x00000001u, 0x00000300u, 0x000000f3u, 0x0000000bu, 0x00000008u,
        0x000000ffu, 0x00000001u, 0x00001228u, 0x0000110bu, 0x00000e1au, 0x00000a47u, 0x0000069bu, 0x000003bdu,
        0x000001deu, 0x000000d2u, 0x00000051u, 0x0000001cu, 0x00000008u, 0x00000002u, 0x00000001u, 0x00000000u,
        0x00000000u, 0x00000000u,
      }},
      {FXBH_FXU, {
        0x00000004u, 0x0000000fu, 0x00000300u, 0x0002d600u, 0x00000000u, 0x000000f3u, 0x0000000bu, 0x00000029u,
        0x00000a40u, 0x00000000u, 0xffffff7fu, 0x00000000u, 0x2c9c0000u, 0x2c9c0000u, 0x2d3adc00u, 0x0000018du,
        0x2cc2eb00u, 0x2cc2eb00u, 0x2d3adc00u, 0x000001ddu, 0x2ce9d600u, 0x2ce9d600u, 0x2d3adc00u, 0x000001ddu,
        0x2d10c100u, 0x2d10c100u, 0x2d3adc00u, 0x000000b9u,
      }},
     }},
    {"hal_s5", 1, {600, 0, 256, 8, 45, 0, 0, {1000, 600, 350}, {190, 540, 970, 2000, 3400}}, 5,
     {254, 4095, 301, 215}, 0x2c9c0000u, 0x2c9c0000u, 0x2d380000u, 3,
     {
      {FXBH_FXD, {
        0x2c9c0000u, 0x2cc2eb00u, 0x2ce9d600u, 0x2d10c100u, 0x00000a40u, 0x0026c200u, 0x00000029u, 0x0000000cu,
        0x2d380000u, 0x0002dc00u, 0x00000300u, 0x000000f4u, 0x0000ffffu, 0x000027fcu, 0x000027fcu, 0x0000ffffu,
        0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x00001bcau, 0x00003bfcu, 0x00003bfcu, 0x00002551u,
        0x000001b3u, 0x00000400u, 0x00000400u, 0x00000262u, 0x00008000u, 0x00004000u, 0x00004000u, 0x00008000u,
        0x00000001u, 0x00000008u,
      }},
      {FXBH_FXG, {
        0x2d3adc00u, 0x00000000u, 0x00000000u, 0x00000001u, 0x00000300u, 0x000000f3u, 0x0000000bu, 0x00000008u,
        0x000000ffu, 0x00000001u, 0x00001228u, 0x0000110bu, 0x00000e1au, 0x00000a47u, 0x0000069bu, 0x000003bdu,
        0x000001deu, 0x000000d2u, 0x00000051u, 0x0000001cu, 0x00000008u, 0x00000002u, 0x00000001u, 0x00000000u,
        0x00000000u, 0x00000000u,
      }},
      {FXBH_FXU, {
        0x00000004u, 0x0000000fu, 0x00000300u, 0x0002d600u, 0x00000000u, 0x000000f3u, 0x0000000bu, 0x00000029u,
        0x00000a40u, 0x00000000u, 0xffffff7fu, 0x00000000u, 0x2c9c0000u, 0x2c9c0000u, 0x2d3adc00u, 0x000004a0u,
        0x2cc2eb00u, 0x2cc2eb00u, 0x2d3adc00u, 0x00000687u, 0x2ce9d600u, 0x2ce9d600u, 0x2d3adc00u, 0x00000687u,
        0x2d10c100u, 0x2d10c100u, 0x2d3adc00u, 0x00000244u,
      }},
     }},
    {"hal_cap", 1, {600, 900, 256, 0, 12, 0, 0, {1000, 600, 350}, {190, 540, 970, 2000, 3400}}, 2,
     {64, 1023, 150, 470}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, 3,
     {
      {FXBH_FXD, {
        0x2c000000u, 0x2c26eb00u, 0x2c4dd600u, 0x2c74c100u, 0x00000a40u, 0x0026c200u, 0x00000029u, 0x0000000cu,
        0x2d380000u, 0x0002dc00u, 0x00000300u, 0x000000f4u, 0x0000ffffu, 0x000009fcu, 0x000009fcu, 0x0000ffffu,
        0x00000c82u, 0x00000e7cu, 0x00000e7cu, 0x000004acu, 0x00000a60u, 0x00000bfcu, 0x00000bfcu, 0x000003feu,
        0x0000036au, 0x00000400u, 0x00000400u, 0x00000117u, 0x00008000u, 0x00004000u, 0x00004000u, 0x00008000u,
        0x00000000u, 0x00000000u,
      }},
      {FXBH_FXG, {
        0x2d3adc00u, 0x00000000u, 0x00000000u, 0x00000001u, 0x00000300u, 0x000000f3u, 0x0000000bu, 0x00000008u,
        0x000000ffu, 0x00000001u, 0x00004416u, 0x00001bfdu, 0x000001f2u, 0x00000006u, 0x00000000u, 0x00000000u,
        0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
        0x00000000u, 0x00000000u,
      }},
      {FXBH_FXU, {
        0x00000004u, 0x0000000fu, 0x00000300u, 0x0002d600u, 0x00000000u, 0x000000f3u, 0x0000000bu, 0x00000029u,
        0x00000a40u, 0x00000000u, 0xffffff7fu, 0x00000000u, 0x2c000000u, 0x2c9c0000u, 0x2d3adc00u, 0x000000bdu,
        0x2c26eb00u, 0x2cc2eb00u, 0x2d3adc00u, 0x00000085u, 0x2c4dd600u, 0x2ce9d600u, 0x2d3adc00u, 0x00000085u,
        0x2c74c100u, 0x2d10c100u, 0x2d3adc00u, 0x00000015u,
      }},
     }},
    {"bloom_edge", 0, {120, 350, 256, 4, 7, 26, 950, {0, 0, 0}, {1, 2, 3, 4, 20000}}, 5,
     {0, 16383, 64, 2047}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, 6,
     {
      {FXBH_FXD, {
        0x2c000000u, 0x2c26eb00u, 0x2c4dd600u, 0x2c74c100u, 0x00000a40u, 0x0026c200u, 0x00000029u, 0x0000000cu,
        0x2d380000u, 0x0002dc00u, 0x00000300u, 0x000000f4u, 0x00003d70u, 0x00001eb8u, 0x00001eb8u, 0x000001ecu,
        0x0000b330u, 0x00005998u, 0x00005998u, 0x0000059au, 0x0000ffffu, 0x0000fbfcu, 0x0000fbfcu, 0x00000fc2u,
        0x00000800u, 0x00000400u, 0x00000400u, 0x00000040u, 0x00008000u, 0x00004000u, 0x00004000u, 0x00008000u,
        0x00000002u, 0x00000004u,
      }},
      {FXBH_FXD, {
        0x2d380000u, 0x2d3adc00u, 0x2d3adc00u, 0x2d3db800u, 0x00000300u, 0x0002d000u, 0x0000000cu, 0x00000003u,
        0x2d409400u, 0x00002dc0u, 0x000000c0u, 0x0000003du, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
        0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu,
        0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00004000u, 0x00002000u, 0x00002000u, 0x00004000u,
        0x00000002u, 0x00000000u,
      }},
      {FXBH_FXG, {
        0x2d409400u, 0x2d40c1c0u, 0x2d40ef80u, 0x00000003u, 0x000000c0u, 0x0000003du, 0x00000003u, 0x00000012u,
        0x0003ffffu, 0x00000001u, 0x000074b8u, 0x000005a4u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
        0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
        0x00000000u, 0x00000000u,
      }},
      {FXBH_FXG, {
        0x2d380000u, 0x2d3adc00u, 0x2d3db800u, 0x00000003u, 0x00000300u, 0x000000f3u, 0x0000000bu, 0x00000008u,
        0x000000ffu, 0x00000001u, 0x00006f9eu, 0x00000830u, 0x00000001u, 0x00000000u, 0x00000000u, 0x00000000u,
        0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
        0x00000000u, 0x00000000u,
      }},
      {FXBH_FXU, {
        0x00000003u, 0x0000000au, 0x000000c0u, 0x00002d00u, 0x00000000u, 0x0000003du, 0x00000003u, 0x0000000bu,
        0x00000300u, 0x00000000u, 0xfffdffffu, 0x00000000u, 0x2d380000u, 0x2d380000u, 0x2d409400u, 0x00004c00u,
        0x2d3adc00u, 0x2d3adc00u, 0x2d40c1c0u, 0x00004c00u, 0x2d3db800u, 0x2d3db800u, 0x2d40ef80u, 0x00004c00u,
        0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
      }},
      {FXBH_FXU, {
        0x00000004u, 0x0000000fu, 0x00000300u, 0x0002d600u, 0x00000000u, 0x000000f3u, 0x0000000bu, 0x00000029u,
        0x00000a40u, 0x00000000u, 0xffffff7fu, 0x00000000u, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, 0x00000666u,
        0x2c26eb00u, 0x2cc2eb00u, 0x2d3adc00u, 0x00000666u, 0x2c4dd600u, 0x2ce9d600u, 0x2d3adc00u, 0x00000666u,
        0x2c74c100u, 0x2d10c100u, 0x2d3db800u, 0x00000666u,
      }},
     }},
    {"hal_edge", 1, {600, 0, 256, 15, 192, 0, 0, {2000, 0, 2000}, {20000, 20000, 20000, 20000, 20000}}, 4,
     {100, 4000, 64, 64}, 0x2c9c0000u, 0x2c9c0000u, 0x2d380000u, 3,
     {
      {FXBH_FXD, {
        0x2c9c0000u, 0x2cc2eb00u, 0x2ce9d600u, 0x2d10c100u, 0x00000a40u, 0x0026c200u, 0x00000029u, 0x0000000cu,
        0x2d380000u, 0x0002dc00u, 0x00000300u, 0x000000f4u, 0x0000ffffu, 0x00002620u, 0x00002620u, 0x0000ffffu,
        0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x0000ffffu, 0x00007370u, 0x00003a80u, 0x00003a80u, 0x00007370u,
        0x00000800u, 0x00000400u, 0x00000400u, 0x00000800u, 0x00008000u, 0x00004000u, 0x00004000u, 0x00008000u,
        0x00000002u, 0x0000000fu,
      }},
      {FXBH_FXG, {
        0x2d3adc00u, 0x00000000u, 0x00000000u, 0x00000001u, 0x00000300u, 0x000000f3u, 0x0000000bu, 0x00000008u,
        0x000000ffu, 0x00000004u, 0x00000896u, 0x0000087au, 0x00000821u, 0x00000796u, 0x000006e2u, 0x00000613u,
        0x00000536u, 0x0000045au, 0x00000388u, 0x000002cau, 0x00000225u, 0x0000019au, 0x0000012au, 0x000000d2u,
        0x00000091u, 0x00000061u,
      }},
      {FXBH_FXU, {
        0x00000004u, 0x0000000cu, 0x00000300u, 0x0002d600u, 0x00000000u, 0x000000f3u, 0x0000000bu, 0x00000029u,
        0x00000a40u, 0x00000000u, 0xffffff7fu, 0x00000000u, 0x2c9c0000u, 0x2c9c0000u, 0x2d3adc00u, 0x00004000u,
        0x2cc2eb00u, 0x2cc2eb00u, 0x2d3adc00u, 0x00000000u, 0x2ce9d600u, 0x2ce9d600u, 0x2d3adc00u, 0x00000000u,
        0x2d10c100u, 0x2d10c100u, 0x2d3adc00u, 0x00004000u,
      }},
     }},
};

/* The refusals: the settings past a limit, the code expected (0: taken) */
static const fxbh_refusal fxbh_refusals[] = {
    {"strength0", 0, {120, 350, 256, 4, 120, 600, 750, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 0, {256, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, -1},
    {"strength6", 1, {600, 0, 256, 8, 45, 0, 0, {1000, 600, 350}, {190, 540, 970, 2000, 3400}}, 6, {256, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, -1},
    {"black_white", 0, {120, 350, 256, 4, 120, 600, 750, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 3, {4095, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, -2},
    {"white_big", 0, {120, 350, 256, 4, 120, 600, 750, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 3, {256, 16384, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, -2},
    {"wb_low", 0, {120, 350, 256, 4, 120, 600, 750, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 3, {256, 4095, 63, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, -2},
    {"wb_high", 1, {600, 0, 256, 8, 45, 0, 0, {1000, 600, 350}, {190, 540, 970, 2000, 3400}}, 3, {256, 4095, 256, 2048}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, -2},
    {"thr", 0, {1001, 350, 256, 4, 120, 600, 750, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 3, {256, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, -3},
    {"cap", 1, {600, 1001, 256, 8, 45, 0, 0, {1000, 600, 350}, {190, 540, 970, 2000, 3400}}, 3, {256, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, -3},
    {"margin", 0, {120, 350, 3839, 4, 120, 600, 750, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 3, {256, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, -4},
    {"e16", 1, {600, 0, 256, 16, 45, 0, 0, {1000, 600, 350}, {190, 540, 970, 2000, 3400}}, 3, {256, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, -4},
    {"ex", 0, {120, 350, 3000, 15, 120, 600, 750, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 3, {256, 4095, 64, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, -4},
    {"sigma_lo", 0, {120, 350, 256, 4, 6, 600, 750, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 3, {256, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, -5},
    {"sigma_hi", 1, {600, 0, 256, 8, 193, 0, 0, {1000, 600, 350}, {190, 540, 970, 2000, 3400}}, 3, {256, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, -5},
    {"sigma2_lo", 0, {120, 350, 256, 4, 120, 25, 750, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 3, {256, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, -5},
    {"sigma2_hi", 0, {120, 350, 256, 4, 120, 769, 750, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 3, {256, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, -5},
    {"sigma0", 1, {600, 0, 256, 8, 0, 0, 0, {1000, 600, 350}, {190, 540, 970, 2000, 3400}}, 3, {256, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, -5},
    {"tail", 0, {120, 350, 256, 4, 120, 600, 951, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 3, {256, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, -6},
    {"gain", 0, {120, 350, 256, 4, 120, 600, 750, {0, 0, 0}, {1600, 2300, 20001, 4400, 5800}}, 3, {256, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, -7},
    {"col", 1, {600, 0, 256, 8, 45, 0, 0, {1000, 2001, 350}, {190, 540, 970, 2000, 3400}}, 3, {256, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, -7},
    {"addr_align", 0, {120, 350, 256, 4, 120, 600, 750, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 3, {256, 4095, 256, 192}, 0x2c000020u, 0x2c9c0000u, 0x2d380000u, -8},
    {"addr_over", 1, {600, 0, 256, 8, 45, 0, 0, {1000, 600, 350}, {190, 540, 970, 2000, 3400}}, 3, {256, 4095, 256, 192}, 0x2c9c0000u, 0x2c9c0000u, 0x2d37abc0u, -8},
    {"addr_4g", 0, {120, 350, 256, 4, 120, 600, 750, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 3, {256, 4095, 256, 192}, 0xffffffc0u, 0x2c9c0000u, 0x2d380000u, -8},
    {"addr_end", 1, {600, 0, 256, 8, 45, 0, 0, {1000, 600, 350}, {190, 540, 970, 2000, 3400}}, 3, {256, 4095, 256, 192}, 0x2c000000u, 0xff645400u, 0x2d380000u, -8},
    {"notail_sigma2", 0, {120, 350, 256, 4, 120, 0, 0, {0, 0, 0}, {1600, 2300, 3300, 4400, 5800}}, 3, {256, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, 0},
    {"hal_tail", 1, {600, 0, 256, 8, 45, 0, 999, {1000, 600, 350}, {190, 540, 970, 2000, 3400}}, 3, {256, 4095, 256, 192}, 0x2c000000u, 0x2c9c0000u, 0x2d380000u, 0},
};
/* END GENERATED */

static int run(u32 halation, const fxbh_set *s, u32 strength, const fxbh_shot *shot, u32 m_in, u32 m_out, u32 scratch,
               fxbh_reqs *r)
{
    return halation ? fxbh_halation(s, strength, shot, m_in, m_out, scratch, r)
                    : fxbh_bloom(s, strength, shot, m_in, m_out, scratch, r);
}

static void test_cases(void)
{
    static const u32 bytes[3] = {136, 104, 112};
    fxbh_reqs r;
    u32 c, i, k, same;

    for (c = 0; c < sizeof fxbh_cases / sizeof fxbh_cases[0]; c++) {
        const fxbh_case *t = &fxbh_cases[c];
        int rc = run(t->halation, &t->set, t->strength, &t->shot, t->m_in, t->m_out, t->scratch, &r);

        check(rc == FXBH_OK, "refused", t->name);
        check(r.n == t->n, "requests", t->name);
        for (i = 0; i < t->n && i < r.n; i++) {
            check(r.prog[i] == t->req[i].prog, "program", t->name);
            check(r.bytes[i] == bytes[r.prog[i] % 3], "bytes", t->name);
            for (same = 1, k = 0; k < FXBH_WORDS; k++)
                if (r.w[i][k] != t->req[i].w[k]) {
                    fprintf(stderr, "%s: request %u word %u: %#x, expected %#x\n", t->name, i, k, r.w[i][k],
                            t->req[i].w[k]);
                    same = 0;
                }
            check(same, "words", t->name);
        }
    }
}

static void test_refusals(void)
{
    fxbh_reqs r;
    u32 c;

    for (c = 0; c < sizeof fxbh_refusals / sizeof fxbh_refusals[0]; c++) {
        const fxbh_refusal *t = &fxbh_refusals[c];
        int rc = run(t->halation, &t->set, t->strength, &t->shot, t->m_in, t->m_out, t->scratch, &r);

        if (rc != t->code)
            fprintf(stderr, "%s: code %d (%s), expected %d (%s)\n", t->name, rc, fxbh_why(rc), t->code,
                    fxbh_why(t->code));
        check(rc == t->code, "code", t->name);
        check(rc == FXBH_OK ? r.n > 0 : r.n == 0, "requests after the answer", t->name);
    }
    check(fxbh_why(FXBH_E_SIGMA)[0] == 's' && fxbh_why(1)[0] == '?' && fxbh_why(-9)[0] == '?', "why", "codes");
}

/* The helpers against the host's 64-bit arithmetic, over a spread of values (every edge of the 16-bit halves) */
static void test_helpers(void)
{
    static const u32 v[] = {0, 1, 2, 3, 0x7fff, 0x8000, 0xffff, 0x10000, 0x10001, 0x1ffff, 0x123456, 0x7ffffff,
                            0x8000000, 0x1fffffff, 0x20000000, 0x2aaaaaab, 0x3fffffff, 0x40000000, 947573834u, 145315154u};
    const u32 nv = sizeof v / sizeof v[0];
    u32 i, j, sh, ok = 1, s;
    unsigned long long x = 0x9e3779b97f4a7c15ull;

    for (i = 0; i < nv; i++)
        for (j = 0; j < nv; j++)
            if (fxbh_mul30(v[i], v[j]) != (u32)(((unsigned long long)v[i] * v[j] + (1u << 29)) >> 30))
                ok = 0;
    for (i = 0; i < 200000; i++) {
        u32 a, b;

        x = x * 6364136223846793005ull + 1442695040888963407ull;
        a = (u32)(x >> 33) & 0x7fffffffu;
        b = (u32)(x >> 2) & 0x7fffffffu;
        a = a > 0x40000000u ? a - 0x40000000u : a;
        b = b > 0x40000000u ? b - 0x40000000u : b;
        if (fxbh_mul30(a, b) != (u32)(((unsigned long long)a * b + (1u << 29)) >> 30))
            ok = 0;
    }
    check(ok, "mul30", "helpers");
    for (ok = 1, i = 0; i < 200000; i++) {
        u32 num, den, want;
        unsigned long long q;

        x = x * 6364136223846793005ull + 1442695040888963407ull;
        den = 1u + ((u32)(x >> 33) & (i & 1 ? 0x7fffffffu : 0xffffu));
        num = (u32)(x >> 7) & (i & 2 ? 0xffffffffu : 0xffffu);
        sh = (u32)(x >> 3) % 28u;
        q = (((unsigned long long)num << (sh + 1)) / den + 1u) >> 1;
        want = num / den > (0xffffu >> sh) ? 0xffffffffu : (u32)q;
        if (fxbh_div_sh(num, sh, den) != want)
            ok = 0;
    }
    check(ok, "div_sh", "helpers");
    /* the gaussian: the 31 weights sum to 32768, w0 in 1..32767, the side weights fall off; for every sigma taken */
    for (ok = 1, s = 1; s <= 800; s++) {
        u32 k, w[16], n, sum, d;

        for (k = 16; k <= 64; k += 48) {
            if (fxbh_gauss(s, k, &n, w) != FXBH_OK)
                continue;
            for (sum = w[0], d = 1; d < 16; d++) {
                sum += 2u * w[d];
                if (w[d] > w[d - 1])
                    ok = 0;
            }
            if (sum != 32768u || w[0] == 0 || w[0] > 0x7fffu || n < 1 || n > 4)
                ok = 0;
        }
    }
    check(ok, "gauss", "helpers");
    {
        u32 w[16], n;

        check(fxbh_gauss(6, 16, &n, w) == FXBH_E_SIGMA && fxbh_gauss(7, 16, &n, w) == FXBH_OK, "sigma D low", "gauss");
        check(fxbh_gauss(192, 16, &n, w) == FXBH_OK && n == 4 && fxbh_gauss(193, 16, &n, w) == FXBH_E_SIGMA,
              "sigma D high", "gauss");
        check(fxbh_gauss(25, 64, &n, w) == FXBH_E_SIGMA && fxbh_gauss(26, 64, &n, w) == FXBH_OK, "sigma T low", "gauss");
        check(fxbh_gauss(120, 16, &n, w) == FXBH_OK && n == 2 && fxbh_gauss(600, 64, &n, w) == FXBH_OK && n == 3,
              "passes of the defaults", "gauss");
    }
    check(fxbh_scratch_bytes() == 597312u && fxbh_scratch_bytes() % 64u == 0, "scratch", "layout");
}

int main(void)
{
    test_cases();
    test_refusals();
    test_helpers();
    if (!failed)
        printf("ok\n");
    return failed;
}
