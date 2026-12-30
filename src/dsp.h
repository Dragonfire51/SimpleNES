// S-DSP: eight BRR voices with the hardware envelope, Gaussian interpolation,
// noise, echo and the output mixer. It is clocked at 32,040.5 Hz by the APU and
// reads/writes ARAM directly, so sample data and the echo buffer live where the
// driver expects them.
#pragma once
#include <cstdint>
#include <cstring>

#include "serialize.h"

class Dsp {
public:
    static constexpr int kVoiceCount = 8;
    static constexpr int kSampleRate = 32040;

    enum EnvMode { kAttack = 0, kDecay = 1, kSustain = 2, kRelease = 3 };

    uint8_t regs[0x80] = {};

    Dsp() { Reset(); }

    void Reset() {
        std::memset(regs, 0, sizeof regs);
        regs[0x6C] = 0xE0;  // muted, echo writes off, noise stopped
        for (int i = 0; i < kVoiceCount; ++i) voices[i] = Voice{};
        endx = 0;
        noise = 0x4000;
        counter = 0;
        echoOffset = 0;
        echoLength = 0;
        echoBase = 0;
        newKon = 0;
        kon = 0;
        konPrev = 0;
        latchedKoff = 0;
        koffPrev = 0;
        everyOtherSample = true;
        for (int i = 0; i < 8; ++i) {
            echoHistL[i] = 0;
            echoHistR[i] = 0;
        }
    }

    // Savestate block: the 128 registers plus every voice's BRR pointer,
    // interpolator, envelope and last output, which is what makes a loaded game
    // keep playing the note that was sounding.
    void Serialize(state::Writer& out) const {
        out.Tag("DSP1");
        out.Bytes(regs, sizeof regs);
        out.U8(endx);
        out.I16(noise);
        out.I32(counter);
        out.U16(echoOffset);
        for (int i = 0; i < 8; ++i) {
            out.I16(echoHistL[i]);
            out.I16(echoHistR[i]);
        }
        for (const Voice& voice : voices) {
            out.Bytes(voice.buf, sizeof voice.buf);
            out.U8(voice.bufPos);
            out.U16(voice.interpPos);
            out.U16(voice.brrAddr);
            out.U16(voice.brrNextAddr);
            out.U16(voice.startAddr);
            out.U16(voice.loopAddr);
            out.U8(voice.brrOffset);
            out.U8(voice.brrHeader);
            out.I32(voice.env);
            out.I32(voice.hiddenEnv);
            out.I32(voice.envMode);
            out.I32(voice.konDelay);
            out.I16(voice.out);
            out.I32(voice.index);
        }
        out.U32(kFieldCount);
    }

    bool Deserialize(state::Reader& in) {
        if (!in.Tag("DSP1")) return false;
        in.Bytes(regs, sizeof regs);
        endx = in.U8();
        noise = in.I16();
        newKon = 0;
        kon = 0;
        konPrev = 0;
        latchedKoff = 0;
        koffPrev = 0;
        latchedNow = false;
        pendMainL = pendMainR = pendEchoL = pendEchoR = 0;
        counter = in.I32();
        echoOffset = in.U16();
        // The echo latches are not in the payload; rebuild them from the
        // registers so a load resumes on the buffer the driver configured.
        echoBase = regs[0x6D];
        echoLength = uint16_t((regs[0x7D] & 0x0F) * 0x800);
        for (int i = 0; i < 8; ++i) {
            echoHistL[i] = in.I16();
            echoHistR[i] = in.I16();
        }
        for (Voice& voice : voices) {
            in.Bytes(voice.buf, sizeof voice.buf);
            voice.bufPos = in.U8();
            voice.interpPos = in.U16();
            voice.brrAddr = in.U16();
            voice.brrNextAddr = in.U16();
            voice.startAddr = in.U16();
            voice.loopAddr = in.U16();
            voice.brrOffset = in.U8();
            voice.brrHeader = in.U8();
            voice.env = in.I32();
            voice.hiddenEnv = in.I32();
            voice.envMode = in.I32();
            voice.konDelay = in.I32();
            voice.out = in.I16();
            voice.index = in.I32();
        }
        return in.Ok() && in.U32() == kFieldCount;
    }

    void Write(uint8_t address, uint8_t value) {
        address &= 0x7F;
        switch (address) {
            case 0x4C:  // KON: latched two samples later, see Sample()
                regs[address] = value;
                newKon = value;
                break;
            case 0x6C:  // FLG
                regs[address] = value;
                if (value & 0x80) {
                    for (int i = 0; i < kVoiceCount; ++i) {
                        voices[i].envMode = kRelease;
                        voices[i].env = 0;
                        voices[i].hiddenEnv = 0;
                    }
                }
                break;
            case 0x7C:  // ENDX: any write clears every end flag
                endx = 0;
                regs[address] = 0;
                break;
            default:
                regs[address] = value;
                break;
        }
    }

    uint8_t Read(uint8_t address) const {
        address &= 0x7F;
        if (address == 0x7C) return endx;
        if ((address & 0x0F) == 0x08) return uint8_t(voices[address >> 4].env >> 4);
        if ((address & 0x0F) == 0x09) return uint8_t(voices[address >> 4].out >> 8);
        return regs[address];
    }

    // ARAM belongs to the APU; the DSP only reads sample data and writes echo.
    void SetAram(uint8_t* ram) { aramPtr = ram; }

    // Produces one 32,040.5 Hz stereo sample; the echo buffer is written into ARAM.
    void Sample(uint8_t* aram, int16_t& left, int16_t& right) {
        aramPtr = aram;
        if (--counter < 0) counter = kCounterRange - 1;
        UpdateNoise();

        // $4C and $5C are latched once every other sample (DSP clocks 29 and
        // 30). Voices 1..7 are clocked before that and keep the previous
        // latch; voice 0 is clocked at 30 and already sees the new one.
        konPrev = kon;
        koffPrev = latchedKoff;
        const bool konApplyPrev = everyOtherSample;
        everyOtherSample = !everyOtherSample;
        latchedNow = false;
        if (everyOtherSample) {
            newKon &= uint8_t(~kon);
            kon = newKon;
            latchedKoff = regs[0x5C];
            latchedNow = true;
        }

        // Voice 0 is clocked last (phase 30) and its contribution lands in the
        // next sample's mix, so it is carried over instead of added here.
        int32_t mainL = pendMainL, mainR = pendMainR;
        int32_t echoL = pendEchoL, echoR = pendEchoR;
        pendMainL = pendMainR = pendEchoL = pendEchoR = 0;
        for (int i = 0; i < kVoiceCount; ++i) {
            Voice& v = voices[i];
            const int base = i << 4;
            // V1/V2: the directory entry is re-read every sample, and the
            // loop pointer only applies while the voice is running.
            const int entry = ((int(regs[0x5D]) << 8) + int(regs[base + 4]) * 4) & 0xFFFF;
            v.startAddr = uint16_t(aram[entry] | (aram[(entry + 1) & 0xFFFF] << 8));
            v.loopAddr =
                uint16_t(aram[(entry + 2) & 0xFFFF] | (aram[(entry + 3) & 0xFFFF] << 8));
            v.brrNextAddr = v.konDelay ? v.startAddr : v.loopAddr;
            v.brrHeader = aram[v.brrAddr];

            int pitch = 0;
            if (v.konDelay) {
                if (v.konDelay == 5) {
                    v.brrAddr = v.brrNextAddr;
                    v.brrOffset = 1;
                    v.bufPos = 0;
                    v.brrHeader = 0;  // the header of this sample is ignored
                }
                v.env = 0;
                v.hiddenEnv = 0;
                v.interpPos = 0;
                if (--v.konDelay & 3) v.interpPos = 0x4000;
            } else {
                pitch = int(regs[base + 2]) | ((regs[base + 3] & 0x3F) << 8);
                // PMON ($2D): voice n's pitch counter is scaled by the output
                // sample of voice n-1, which this loop has already produced.
                if (i > 0 && (regs[0x2D] & (1u << i)))
                    pitch += ((voices[i - 1].out >> 5) * pitch) >> 10;
            }

            int out = Interpolate(v);
            if (regs[0x3D] & (1u << i)) out = int16_t(noise * 2);
            v.out = int16_t((out * v.env) >> 11 & ~1);

            // An end block with the mute bit silences the voice immediately.
            if ((regs[0x6C] & 0x80) || (v.brrHeader & 3) == 1) {
                v.envMode = kRelease;
                v.env = 0;
            }
            const bool applyKon = (i == 0) ? latchedNow : konApplyPrev;
            const uint8_t konMask = (i == 0) ? kon : konPrev;
            const uint8_t koffMask = (i == 0) ? latchedKoff : koffPrev;
            if (applyKon) {
                if (koffMask & (1u << i)) v.envMode = kRelease;
                if (konMask & (1u << i)) KeyOn(i);
            }
            if (!v.konDelay) RunEnvelope(v);

            int32_t ampL = (v.out * int8_t(regs[base])) >> 7;
            int32_t ampR = (v.out * int8_t(regs[base + 1])) >> 7;
            if (i == 0) {
                pendMainL = ampL;
                pendMainR = ampR;
                if (regs[0x4D] & 1u) {
                    pendEchoL = ampL;
                    pendEchoR = ampR;
                }
            } else {
                mainL = Clamp16(mainL + ampL);
                mainR = Clamp16(mainR + ampR);
                if (regs[0x4D] & (1u << i)) {
                    echoL = Clamp16(echoL + ampL);
                    echoR = Clamp16(echoR + ampR);
                }
            }

            // The decoder keeps running through the key-on delay: the last
            // three samples of it prime the interpolation buffer.
            if (v.interpPos >= 0x4000) {
                DecodeBrr(aram, v);
                v.brrOffset = uint8_t(v.brrOffset + 2);
                if (v.brrOffset >= 9) {
                    v.brrAddr = uint16_t((v.brrAddr + 9) & 0xFFFF);
                    // Header bit 0 marks End+Mute (1) and End+Loop (3).
                    if (v.brrHeader & 1) {
                        v.brrAddr = v.brrNextAddr;
                        endx |= uint8_t(1u << i);
                    }
                    v.brrOffset = 1;
                }
            }
            v.interpPos = uint16_t((v.interpPos & 0x3FFF) + pitch);
            if (v.interpPos > 0x7FFF) v.interpPos = 0x7FFF;
        }
        MixEcho(aram, mainL, mainR, echoL, echoR, left, right);
    }

    int EnvLevel(int voice) const { return voices[voice].env; }
    EnvMode EnvelopeMode(int voice) const { return EnvMode(voices[voice].envMode); }
    uint8_t Endx() const { return endx; }
    int16_t NoiseLevel() const { return noise; }

    // One BRR nibble with its shift and IIR filter. Exposed so host tests can
    // check the documented filter arithmetic without uploading a sample.
    static int BrrSample(int nibble, uint8_t header, int p1, int p2Raw) {
        const int shift = header >> 4;
        int s = (nibble << shift) >> 1;
        if (shift >= 0xD) s = (s >> 25) << 11;  // reserved range behaves as shift 12
        const int filter = header & 0x0C;
        const int p2 = p2Raw >> 1;
        if (filter >= 8) {
            s += p1;
            s -= p2;
            if (filter == 8) {
                s += p2 >> 4;
                s += (p1 * -3) >> 6;
            } else {
                s += (p1 * -13) >> 7;
                s += (p2 * 3) >> 4;
            }
        } else if (filter) {
            s += p1 >> 1;
            s += (-p1) >> 5;
        }
        return s;
    }

private:
    static constexpr uint32_t kFieldCount = 1;

    struct Voice {
        int16_t buf[24] = {};  // 12 decoded samples mirrored for wrap-around
        uint8_t bufPos = 0;
        uint16_t interpPos = 0;
        uint16_t brrAddr = 0;
        uint16_t brrNextAddr = 0;
        uint16_t startAddr = 0;
        uint16_t loopAddr = 0;
        uint8_t brrOffset = 1;
        uint8_t brrHeader = 0;
        int env = 0;
        int hiddenEnv = 0;
        int envMode = kRelease;
        int konDelay = 0;
        int16_t out = 0;
        int index = 0;
    };

    static constexpr int kCounterRange = 2048 * 5 * 3;

    static constexpr uint16_t kCounterRates[32] = {
        kCounterRange + 1, 2048, 1536, 1280, 1024, 768, 640, 512,
        384, 320, 256, 192, 160, 128, 96, 80,
        64, 48, 40, 32, 24, 20, 16, 12,
        10, 8, 6, 5, 4, 3, 2, 1,
    };
    static constexpr uint16_t kCounterOffsets[32] = {
        1, 0, 1040, 536, 0, 1040, 536, 0,
        1040, 536, 0, 1040, 536, 0, 1040, 536,
        0, 1040, 536, 0, 1040, 536, 0, 1040,
        536, 0, 1040, 536, 0, 1040, 0, 0,
    };

    Voice voices[kVoiceCount];
    uint8_t endx = 0;
    uint8_t newKon = 0;
    uint8_t kon = 0;
    uint8_t konPrev = 0;
    uint8_t latchedKoff = 0;
    uint8_t koffPrev = 0;
    bool everyOtherSample = true;
    bool latchedNow = false;
    int32_t pendMainL = 0, pendMainR = 0, pendEchoL = 0, pendEchoR = 0;
    int16_t noise = 0x4000;
    int counter = 0;
    uint16_t echoOffset = 0;
    uint16_t echoLength = 0;
    uint8_t echoBase = 0;
    int16_t echoHistL[8] = {};
    int16_t echoHistR[8] = {};

    // Hardware Gaussian interpolation table (mirrored halves).
    static constexpr int16_t kGauss[512] = {
           0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
           1,    1,    1,    1,    1,    1,    1,    1,    1,    1,    1,    2,    2,    2,    2,    2,
           2,    2,    3,    3,    3,    3,    3,    4,    4,    4,    4,    4,    5,    5,    5,    5,
           6,    6,    6,    6,    7,    7,    7,    8,    8,    8,    9,    9,    9,   10,   10,   10,
          11,   11,   11,   12,   12,   13,   13,   14,   14,   15,   15,   15,   16,   16,   17,   17,
          18,   19,   19,   20,   20,   21,   21,   22,   23,   23,   24,   24,   25,   26,   27,   27,
          28,   29,   29,   30,   31,   32,   32,   33,   34,   35,   36,   36,   37,   38,   39,   40,
          41,   42,   43,   44,   45,   46,   47,   48,   49,   50,   51,   52,   53,   54,   55,   56,
          58,   59,   60,   61,   62,   64,   65,   66,   67,   69,   70,   71,   73,   74,   76,   77,
          78,   80,   81,   83,   84,   86,   87,   89,   90,   92,   94,   95,   97,   99,  100,  102,
         104,  106,  107,  109,  111,  113,  115,  117,  118,  120,  122,  124,  126,  128,  130,  132,
         134,  137,  139,  141,  143,  145,  147,  150,  152,  154,  156,  159,  161,  163,  166,  168,
         171,  173,  175,  178,  180,  183,  186,  188,  191,  193,  196,  199,  201,  204,  207,  210,
         212,  215,  218,  221,  224,  227,  230,  233,  236,  239,  242,  245,  248,  251,  254,  257,
         260,  263,  267,  270,  273,  276,  280,  283,  286,  290,  293,  297,  300,  304,  307,  311,
         314,  318,  321,  325,  328,  332,  336,  339,  343,  347,  351,  354,  358,  362,  366,  370,
         374,  378,  381,  385,  389,  393,  397,  401,  405,  410,  414,  418,  422,  426,  430,  434,
         439,  443,  447,  451,  456,  460,  464,  469,  473,  477,  482,  486,  491,  495,  499,  504,
         508,  513,  517,  522,  527,  531,  536,  540,  545,  550,  554,  559,  563,  568,  573,  577,
         582,  587,  592,  596,  601,  606,  611,  615,  620,  625,  630,  635,  640,  644,  649,  654,
         659,  664,  669,  674,  678,  683,  688,  693,  698,  703,  708,  713,  718,  723,  728,  732,
         737,  742,  747,  752,  757,  762,  767,  772,  777,  782,  787,  792,  797,  802,  806,  811,
         816,  821,  826,  831,  836,  841,  846,  851,  855,  860,  865,  870,  875,  880,  884,  889,
         894,  899,  904,  908,  913,  918,  923,  927,  932,  937,  941,  946,  951,  955,  960,  965,
         969,  974,  978,  983,  988,  992,  997, 1001, 1005, 1010, 1014, 1019, 1023, 1027, 1032, 1036,
        1040, 1045, 1049, 1053, 1057, 1061, 1066, 1070, 1074, 1078, 1082, 1086, 1090, 1094, 1098, 1102,
        1106, 1109, 1113, 1117, 1121, 1125, 1128, 1132, 1136, 1139, 1143, 1146, 1150, 1153, 1157, 1160,
        1164, 1167, 1170, 1174, 1177, 1180, 1183, 1186, 1190, 1193, 1196, 1199, 1202, 1205, 1207, 1210,
        1213, 1216, 1219, 1221, 1224, 1227, 1229, 1232, 1234, 1237, 1239, 1241, 1244, 1246, 1248, 1251,
        1253, 1255, 1257, 1259, 1261, 1263, 1265, 1267, 1269, 1270, 1272, 1274, 1275, 1277, 1279, 1280,
        1282, 1283, 1284, 1286, 1287, 1288, 1290, 1291, 1292, 1293, 1294, 1295, 1296, 1297, 1297, 1298,
        1299, 1300, 1300, 1301, 1302, 1302, 1303, 1303, 1303, 1304, 1304, 1304, 1304, 1304, 1305, 1305,
    };

    static int Clamp16(int32_t value) {
        if (value > 32767) return 32767;
        if (value < -32768) return -32768;
        return int(value);
    }

    unsigned ReadCounter(int rate) const {
        return (unsigned(counter) + kCounterOffsets[rate]) % kCounterRates[rate];
    }

    void KeyOn(int voice) {
        Voice& v = voices[voice];
        v.index = voice;
        v.envMode = kAttack;
        // The start address and the zeroed interpolation buffer are set up by
        // the first sample of the delay, not here, so a key-on written between
        // two samples behaves like the hardware.
        v.konDelay = 5;
        endx &= uint8_t(~(1u << voice));
    }

    uint8_t* aramPtr = nullptr;

    void UpdateNoise() {
        if (ReadCounter(regs[0x6C] & 0x1F) == 0) {
            const int feedback = (noise << 13) ^ (noise << 14);
            noise = int16_t((feedback & 0x4000) ^ (noise >> 1));
        }
    }

    int Interpolate(const Voice& v) const {
        const int idx = (v.interpPos >> 12) + v.bufPos;
        const int offset = (v.interpPos >> 4) & 0xFF;
        const int16_t* fwd = &kGauss[255 - offset];
        const int16_t* rev = &kGauss[offset];
        int out = (fwd[0] * v.buf[idx]) >> 11;
        out += (fwd[256] * v.buf[idx + 1]) >> 11;
        out += (rev[256] * v.buf[idx + 2]) >> 11;
        out = int16_t(out);
        out += (rev[0] * v.buf[idx + 3]) >> 11;
        out = Clamp16(out);
        return out & ~1;
    }

    static void DecodeBrr(uint8_t* aram, Voice& v) {
        const uint8_t header = aram[v.brrAddr];
        v.brrHeader = header;
        int nybbles = aram[(v.brrAddr + v.brrOffset) & 0xFFFF] << 8;
        nybbles |= aram[(v.brrAddr + v.brrOffset + 1) & 0xFFFF];
        int16_t* pos = &v.buf[v.bufPos];
        v.bufPos = uint8_t((v.bufPos + 4) % 12);
        for (int i = 0; i < 4; ++i, nybbles <<= 4) {
            int sample = int16_t(nybbles) >> 12;
            sample = BrrSample(sample, header, pos[11], pos[10]);
            sample = Clamp16(sample);
            sample = int16_t(sample * 2);
            pos[0] = int16_t(sample);
            pos[12] = int16_t(sample);
            ++pos;
        }
    }

    void RunEnvelope(Voice& v) {
        int env = v.env;
        if (v.envMode == kRelease) {
            env -= 0x8;
            if (env < 0) env = 0;
            v.env = env;
            return;
        }
        int rate = 31;
        const int base = v.index << 4;
        int envData = regs[base + 6];  // ADSR2 ($x6)
        const int adsr1 = regs[base + 5];
        if (adsr1 & 0x80) {  // ADSR
            if (v.envMode >= kDecay) {
                env--;
                env -= env >> 8;
                rate = envData & 0x1F;
                if (v.envMode == kDecay) rate = ((adsr1 >> 3) & 0x0E) + 0x10;
            } else {
                rate = (adsr1 & 0x0F) * 2 + 1;
                env += rate < 31 ? 0x20 : 0x400;
            }
        } else {  // GAIN
            envData = regs[base + 7];
            const int mode = envData >> 5;
            if (mode < 4) {
                env = envData * 0x10;
            } else {
                rate = envData & 0x1F;
                if (mode == 4) {
                    env -= 0x20;
                } else if (mode < 6) {
                    env--;
                    env -= env >> 8;
                } else {
                    env += 0x20;
                    if (mode > 6 && unsigned(v.hiddenEnv) >= 0x600) env += 0x8 - 0x20;
                }
            }
        }
        if ((env >> 8) == (envData >> 5) && v.envMode == kDecay) v.envMode = kSustain;
        v.hiddenEnv = env;
        if (unsigned(env) > 0x7FF) {
            env = env < 0 ? 0 : 0x7FF;
            if (v.envMode == kAttack) v.envMode = kDecay;
        }
        if (ReadCounter(rate) == 0) v.env = env;
    }

    void MixEcho(uint8_t* aram, int32_t mainL, int32_t mainR, int32_t echoL,
                 int32_t echoR, int16_t& left, int16_t& right) {
        // ESA and EDL are latched at the end of the previous sample, so the
        // first sample after a reset still reads from address 0.
        const uint16_t base = uint16_t(echoBase) << 8;
        const int ptr = (base + echoOffset) & 0xFFFF;
        const int16_t echoReadL = int16_t(aram[ptr] | (aram[(ptr + 1) & 0xFFFF] << 8));
        const int16_t echoReadR = int16_t(aram[(ptr + 2) & 0xFFFF] | (aram[(ptr + 3) & 0xFFFF] << 8));
        for (int i = 7; i > 0; --i) {
            echoHistL[i] = echoHistL[i - 1];
            echoHistR[i] = echoHistR[i - 1];
        }
        echoHistL[0] = int16_t(echoReadL >> 1);
        echoHistR[0] = int16_t(echoReadR >> 1);

        // Each tap is shifted on its own and the partial sum is dropped to 16
        // bits after the seventh, because the echo loop feeds this back: a
        // rounding difference of half an LSB circulates and grows.
        int32_t accL = 0, accR = 0;
        for (int i = 0; i < 8; ++i) {
            const int tap = int8_t(regs[0x0F + (i << 4)]);
            const int32_t tapL = (echoHistL[7 - i] * tap) >> 6;
            const int32_t tapR = (echoHistR[7 - i] * tap) >> 6;
            if (i == 6) {
                accL = int16_t(accL + tapL);
                accR = int16_t(accR + tapR);
            } else if (i == 7) {
                accL += int16_t(tapL);
                accR += int16_t(tapR);
            } else {
                accL += tapL;
                accR += tapR;
            }
        }
        const int32_t firL = Clamp16(accL) & ~1;
        const int32_t firR = Clamp16(accR) & ~1;

        int32_t l = int16_t((mainL * int8_t(regs[0x0C])) >> 7) +
                    int16_t((firL * int8_t(regs[0x2C])) >> 7);
        int32_t r = int16_t((mainR * int8_t(regs[0x1C])) >> 7) +
                    int16_t((firR * int8_t(regs[0x3C])) >> 7);
        l = Clamp16(l);
        r = Clamp16(r);
        if (regs[0x6C] & 0x40) {
            left = 0;
            right = 0;
        } else {
            left = int16_t(l);
            right = int16_t(r);
        }

        int32_t fbL = echoL + int16_t((firL * int8_t(regs[0x0D])) >> 7);
        int32_t fbR = echoR + int16_t((firR * int8_t(regs[0x0D])) >> 7);
        fbL = Clamp16(fbL) & ~1;
        fbR = Clamp16(fbR) & ~1;
        if (!(regs[0x6C] & 0x20)) {
            aram[ptr] = uint8_t(fbL);
            aram[(ptr + 1) & 0xFFFF] = uint8_t(fbL >> 8);
            aram[(ptr + 2) & 0xFFFF] = uint8_t(fbR);
            aram[(ptr + 3) & 0xFFFF] = uint8_t(fbR >> 8);
        }
        // The length is only re-read while the pointer sits at the start of the
        // buffer, so changing EDL mid-buffer takes effect at the next wrap.
        if (!echoOffset) echoLength = uint16_t((regs[0x7D] & 0x0F) * 0x800);
        echoOffset = uint16_t(echoOffset + 4);
        if (echoOffset >= echoLength) echoOffset = 0;
        echoBase = regs[0x6D];
    }
};
