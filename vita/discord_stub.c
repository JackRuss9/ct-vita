/* What the rest of the runtime uses of discord_presence.c, without Discord. */
#include "discord_presence.h"
#include "rt.h"


#define PARTY_LIVE GAME_ADDR(0x020728fcu, 0x0207291cu) /* u32: pointer to the live party (3 x u8), changed at once */
#define PARTY GAME_ADDR(0x020731f0u, 0x02073210u)    /* 3 x u8: the party's characters, 0xff none (save +0xd38): as of the last save */

void dp_frame(void) {}

int game_party(int slot) {
    uint32_t live = rt_r32(PARTY_LIVE), at = live >= 0x02000000u && live < 0x02400000u ? live : PARTY;
    uint8_t c = rt_r8(at + (uint32_t)slot);
    return c == 0xff ? -1 : c;
}
