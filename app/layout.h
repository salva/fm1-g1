/* Map 4. The linker resolves the SND1 address; its checked length sets
 * the first writable sector. The SDK trailer is outside the sound CRC. */
#define G1_MIN_SECTOR 0x50u
#define G1_MAX_SECTOR 0x93u
#define G1_TAIL_SECTORS (0xffu - 0xe5u)
#define G1_COUNT(first) (0xe0u - (first) + G1_TAIL_SECTORS)
static unsigned g1_first;
static unsigned g1_sector(unsigned s)
{
    unsigned physical = g1_first + s;
    return physical < 0xe0 ? physical : physical + 5;
}
