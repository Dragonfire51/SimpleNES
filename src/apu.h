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
    uint8_t outPorts[4] = {};
    // CPU-visible side of the link: the SPC700 owns what the S-CPU reads.
    mutable uint8_t apuToCpu[4] = {};       // what the SPC700 side writes back
    Stage stage = Stage::WaitIpl;
    // Once the S-CPU has read the IPL word the ports become a two-way latch:
    // games write a byte counter to $2140 and wait to read it back.
    mutable bool iplSeen = false;
    uint16_t transferAddress = 0;
    uint8_t transferIndex = 0;
    bool firstTransfer = true;
    uint16_t entryPoint = 0;
    uint32_t bytesUploaded = 0;

    void Reset() {
        std::memset(aram, 0, sizeof(aram));
        std::memset(ports, 0, sizeof(ports));
        std::memset(outPorts, 0, sizeof(outPorts));
        // The IPL boot ROM announces itself with the $BBAA word on $2140/$2141,
        // which is what games compare against before sending the sound driver.
        outPorts[0] = 0xAA;
        outPorts[1] = 0xBB;
        stage = Stage::WaitIpl;
        iplSeen = false;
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
                // $CC starts the transfer; Super Mario World sends it on $2140
                // and waits for the echo there, other games use $2141.
                if (index == 0 && value == 0xCC) {
                    stage = Stage::Transfer;
                    outPorts[0] = 0xCC;
                    break;
                }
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
                // Documented IPL protocol: $2140 carries the byte counter and
                // the IPL echoes it, $2141 carries the data byte. A zero counter
                // ends the transfer and the next address pair is the entry point.
                if (index == 0) {
                    // A zero counter is a normal index, not a terminator: games
                    // start at zero and would stop uploading otherwise.
                    transferIndex = value;
                    iplDrove = true;
                } else if (index == 1) {
                    aram[transferAddress] = value;
                    transferAddress = uint16_t(transferAddress + 1);
                    ++bytesUploaded;
                    // $2140 acknowledges each byte by echoing it back; Super Mario
                    // World swaps the byte into B and compares against $2140.
                    outPorts[0] = value;
                } else {
                    outPorts[index] = value;
                }
                break;
            case Stage::Run:
                break;
        }
        // Latch: after the CPU has read the IPL word, every write is readable
        // back, so handshake loops terminate even with no driver loaded. Before
        // that the ports must keep the $BBAA word, or the boot check fails.
        // During a transfer the IPL owns $2140, so the CPU's own writes there
        // must not overwrite the acknowledgement.
        if (index <= 3 && iplSeen && !(index == 0 && stage == Stage::Transfer))
            outPorts[index] = value;
    }

    // $2140-$2143 read by the S-CPU.
    uint8_t ReadPort(int index) const {
        if (index == 0 && outPorts[0] == 0xAA) iplSeen = true;
        for (int i = 0; i < 4; ++i) apuToCpu[i] = outPorts[i];
        return apuToCpu[index & 3];
    }

    bool Ready() const { return stage == Stage::Run; }
};
