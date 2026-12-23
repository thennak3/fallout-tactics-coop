// ---- What every copy takes from the host at a session's start, and when a re-sync may save: the parts with nothing
// of the game in them (settings_sync.inc and save_transfer.inc use them on the game; the fuzz target test/fuzz runs the
// same code on a fake world) ----
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace session {

// The quartermasters' stock is text, "name<TAB>count<LF>...", and grows all campaign long: what each mission adds, and
// every kind of thing the players sell. All the game's items, weapons and armour are 349 kinds, 15.4 KB. Up to 0.12.0
// the text had to fit the records as it was (5100 bytes), and the sprintf_s that ran out of room ended the host's
// process at the session's start (issue 3: saves made after Junction City). Now the text has room for several
// times all there is, and goes out compressed.
const int kStockMaxText = 64 * 1024;

// Adds one line. False (and nothing written past `cap`): no room.
inline bool AddStockLine(char* out, int cap, int* len, const char* name, int count) {
    int w = snprintf(out + *len, cap - *len, "%s\t%d\n", name, count);
    if (w < 0 || w >= cap - *len) return false;
    *len += w;
    return true;
}

// On the wire: the text's length and the packed size (4 bytes each), then the packed bytes, in records' 23 bytes from
// [4] on: the record's index and how many there are (12 bits each), then 20 bytes. All the game's 349 kinds pack into
// 6.7 KB, 336 records; the game takes 1000 commands in one tick at most.
const int kStockChunk = 20;
const int kStockRecord = 3 + kStockChunk;
const int kStockMaxChunks = 600;
const int kStockHead = 8;
const int kStockMaxWire = kStockMaxChunks * kStockChunk;

// pack(src, n, dst, cap): the packed size, 0 if it doesn't fit. Returns the records needed, 0: can't be sent.
template <class Pack>
int PackStock(const char* text, int text_len, uint8_t (&wire)[kStockMaxWire], Pack pack) {
    memset(wire, 0, sizeof(wire));
    uint32_t raw = static_cast<uint32_t>(text_len), size = 0;
    if (raw) size = pack(reinterpret_cast<const uint8_t*>(text), raw, wire + kStockHead, kStockMaxWire - kStockHead);
    if (raw && !size) return 0;
    memcpy(wire, &raw, 4);
    memcpy(wire + 4, &size, 4);
    return static_cast<int>((kStockHead + size + kStockChunk - 1) / kStockChunk);
}

inline void StockRecord(const uint8_t* wire, int i, int chunks, uint8_t* out) {
    out[0] = static_cast<uint8_t>(i);
    out[1] = static_cast<uint8_t>(chunks);
    out[2] = static_cast<uint8_t>((i >> 8) << 4 | chunks >> 8);
    memcpy(out + 3, wire + i * kStockChunk, kStockChunk);
}

// Every copy, as the records act (the same frame everywhere). A record lost or out of order, or bytes that don't
// unpack to the text: this session keeps its own list (Feed never completes).
struct StockAssembler {
    uint8_t wire[kStockMaxWire];
    char text[kStockMaxText + 1];
    int got = 0;
    template <class Unpack>  // unpack(src, n, dst, cap): the unpacked size
    bool Feed(const uint8_t* rec, Unpack unpack) {
        int i = rec[0] | (rec[2] >> 4) << 8, chunks = rec[1] | (rec[2] & 15) << 8;
        if (i == 0) got = 0;
        if (i != got || chunks <= 0 || chunks > kStockMaxChunks || i >= chunks) return false;
        memcpy(wire + i * kStockChunk, rec + 3, kStockChunk);
        if (++got < chunks) return false;
        uint32_t raw, size;
        memcpy(&raw, wire, 4);
        memcpy(&size, wire + 4, 4);
        if (raw > static_cast<uint32_t>(kStockMaxText) || size > static_cast<uint32_t>(chunks * kStockChunk - kStockHead)) return false;
        if (raw && unpack(wire + kStockHead, size, reinterpret_cast<uint8_t*>(text), static_cast<uint32_t>(kStockMaxText)) != raw) return false;
        text[raw] = 0;
        return true;
    }
};

// Each "name<TAB>count" line of the text, in order (the text is cut up in place).
template <class F>
void ForEachStockLine(char* text, F f) {
    for (char* line = text; *line;) {
        char* tab = strchr(line, '\t');
        char* end = strchr(line, '\n');
        if (!tab || !end || tab > end) break;
        *tab = 0;
        *end = 0;
        f(line, atoi(tab + 1));
        line = end + 1;
    }
}

// The entity serial counter (0x8be148) is not in a save: at the start of every session every copy takes the host's,
// well past anything any copy has handed out yet.
const uint32_t kSerialMargin = 0x100000;
inline uint32_t SessionSerial(uint32_t host_serial) { return host_serial + kSerialMargin; }

// A re-sync's quick-save waits for any shop to close (saved meanwhile, the merchant's own inventory is set aside for
// the shop's stock), but not for ever: a player's shop may stay open a long time.
const uint32_t kResyncShopWaitMs = 120000;
enum class Gate { Save, Wait, SaveAfterWaiting };
inline Gate ResyncGate(bool shop_busy, bool forced, uint32_t waited_ms) {
    if (!shop_busy || forced) return Gate::Save;
    return waited_ms < kResyncShopWaitMs ? Gate::Wait : Gate::SaveAfterWaiting;
}

}  // namespace session
