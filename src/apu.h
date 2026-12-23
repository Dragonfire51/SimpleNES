#pragma once
#include <cstdint>
#include <cstring>

// APU side of the S-CPU link: 64 KiB ARAM, the four ports and the IPL boot ROM
// protocol. The SPC700 core that executes the uploaded code comes next; until
// then this state machine speaks the same handshake so a game gets past the
// boot sequence instead of spinning on $2140.
class Apu {
public:
    static constexpr uint32_t kAramBytes = 0x10000;

    enum class Stage { WaitIpl, WaitAddress, Transfer, Run };

    uint8_t aram[kAramBytes] = {};
    uint8_t ports[4] = {};
    uint8_t outPorts[4] = {};       // what the SPC700 side writes back
    Stage stage = Stage::WaitIpl;
    uint16_t transferAddress = 0;
    uint8_t transferIndex = 0;
    bool firstTransfer = true;
    uint16_t entryPoint = 0;
    uint32_t bytesUploaded = 0;

    void Reset() {
        std::memset(aram, 0, sizeof(aram));
        std::memset(ports, 0, sizeof(ports));
        // The IPL boot ROM announces itself with the $BBAA word on $2140/$2141,
        // which is what games compare against before sending the sound driver.
        outPorts[0] = 0xAA;
        outPorts[1] = 0xBB;
        std::memset(outPorts, 0, sizeof(outPorts));
        stage = Stage::WaitIpl;
        transferAddress = 0;
        transferIndex = 0;
        firstTransfer = true;
        entryPoint = 0;
        bytesUploaded = 0;
    }

    // $2140-$2143 written by the S-CPU.
    void WritePort(int index, uint8_t value) {
        bool iplDrove = false;
        ports[index & 3] = value;
        switch (stage) {
            case Stage::WaitIpl:
                // The S-CPU stores the $BBAA word: $AA lands in $2140, $BB in $2141.
                if (index == 1 && ports[0] == 0xAA && value == 0xBB) {
                    outPorts[0] = 0xAA;  // IPL echoes the word back
                    outPorts[1] = 0xBB;
                    stage = Stage::WaitAddress;
                }
                break;
            case Stage::WaitAddress:
                if (index == 1 && value == 0xCC) {
                    transferAddress = uint16_t(outPorts[2] | (uint16_t(outPorts[3]) << 8));
                    outPorts[1] = 0xCC;   // $2141 acknowledges the start command
                    transferIndex = 0;
                    stage = Stage::Transfer;
                } else if (index == 2) {
                    outPorts[2] = value;
                } else if (index == 3) {
                    outPorts[3] = value;
                }
                break;
            case Stage::Transfer:
                if (index == 0) {
                    aram[transferAddress] = value;
                    transferAddress = uint16_t(transferAddress + 1);
                    ++bytesUploaded;
                    outPorts[0] = value;
                } else if (index == 1) {
                    // Index 0 ends the transfer: the next address pair is the entry point.
                    if (value == 0 && transferIndex > 0) {
                        entryPoint = uint16_t(outPorts[2] | (uint16_t(outPorts[3]) << 8));
                        outPorts[1] = 0;
                        stage = Stage::Run;
                        break;
                    }
                    transferIndex = uint8_t(value + 1);
                    outPorts[1] = transferIndex;  // IPL echoes index + 1
                    iplDrove = true;
                } else {
                    outPorts[index] = value;
                }
                break;
            case Stage::Run:
                break;
        }
        // $2140-$2143 are latches: reading one returns the last value written
        // by either side, so a write mirrors into the readable side unless the
        // IPL above replaced it with its own handshake value.
        if (stage == Stage::Run && index <= 3) outPorts[index] = value;
        else if (index <= 3 && !iplDrove) outPorts[index] = value;
    }

    // $2140-$2143 read by the S-CPU.
    uint8_t ReadPort(int index) const { return outPorts[index & 3]; }

    bool Ready() const { return stage == Stage::Run; }
};
