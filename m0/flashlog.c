/* flashlog on the SAMD21's NVM controller (datasheet 22): manual page
 * writes (CTRLB.MANW), a 64-byte page buffer loaded by writing to the
 * flash addresses themselves, the WP command to program it, ER to erase
 * a 256-byte row. The CPU stalls on flash fetches while a page is
 * programmed (~2.5 ms), which nothing here minds.
 *
 * Records are collected four at a time (one page) in RAM and written as a
 * page, so each page is programmed once after erase. Losing power loses at
 * most the last three. At start-up the first erased record marks the end;
 * the next page boundary from there is where writing resumes, after a
 * session record. Readers skip records whose flags are 0xFF: the erased
 * slots a page written early (flog_flush, before a download) leaves. */
#include <string.h>
#include "../bare/flashlog.h"
#include "../lib/lf_radio/src/samd21_regs.h"

#define FLOG_START 0x20000u
#define FLOG_END   0x40000u
#define PER_PAGE   (NVM_PAGE / sizeof(flog_rec))
#define CAP        ((FLOG_END - FLOG_START) / sizeof(flog_rec))
_Static_assert(sizeof(flog_rec) == 16, "flog_rec must be 16 bytes");

static const flog_rec *const flash = (const flog_rec *)FLOG_START;
static uint16_t written;                /* records in flash (page multiple) */
static flog_rec page[PER_PAGE];
static uint8_t in_page;                 /* records waiting in RAM           */

static void nvm_wait(void) { while (!(NVMCTRL_INTFLAG & NVMCTRL_INTFLAG_READY)) { } }

static void nvm_cmd(uint16_t cmd, uint32_t addr)
{
    nvm_wait();
    NVMCTRL_STATUS = 0x1E;                  /* clear old error flags        */
    NVMCTRL_ADDR = addr >> 1;               /* in 16-bit words              */
    NVMCTRL_CTRLA = cmd;
    nvm_wait();
}

static void write_page(void)
{
    uint32_t addr = FLOG_START + (uint32_t)written * sizeof(flog_rec);
    const uint32_t *src = (const uint32_t *)page;
    volatile uint32_t *dst = (volatile uint32_t *)addr;
    if (written + PER_PAGE > CAP) return;
    NVMCTRL_CTRLB |= NVMCTRL_CTRLB_MANW;
    nvm_cmd(NVMCTRL_CMD_PBC, addr);
    for (unsigned i = 0; i < NVM_PAGE / 4; i++) dst[i] = src[i];
    nvm_cmd(NVMCTRL_CMD_WP, addr);
    nvm_cmd(NVMCTRL_CMD_INVALL, addr);      /* reads see the new data       */
    written += PER_PAGE;
    in_page = 0;
    memset(page, 0xFF, sizeof page);
}

void flog_init(void)
{
    uint16_t n = 0, last_session = 0;
    flog_rec s;
    memset(page, 0xFF, sizeof page);
    /* A page is in use if its first record is; a page written early by
     * flog_flush has erased slots after its records, which are skipped. */
    while (n < CAP && flash[n].flags != 0xFF) {
        for (unsigned i = 0; i < PER_PAGE; i++)
            if (flash[n + i].flags != 0xFF && (flash[n + i].flags & FLOG_SESSION))
                last_session = flash[n + i].seq;
        n = (uint16_t)(n + PER_PAGE);
    }
    written = n;
    memset(&s, 0, sizeof s);
    s.flags = FLOG_SESSION;
    s.seq = (uint8_t)(last_session + 1);
    flog_add(&s);
}

int flog_add(const flog_rec *r)
{
    if (written + in_page >= CAP) return -1;
    page[in_page++] = *r;
    if (in_page == PER_PAGE) write_page();
    return 0;
}

void flog_flush(void)
{
    if (in_page) write_page();              /* the rest of the page stays 0xFF */
}

uint16_t flog_count(void) { return (uint16_t)(written + in_page); }
uint16_t flog_capacity(void) { return (uint16_t)CAP; }

const flog_rec *flog_get(uint16_t i)          /* 0 past the end; may be erased */
{
    if (i < written) return &flash[i];
    if (i < written + in_page) return &page[i - written];
    return 0;
}

void flog_clear(void)
{
    for (uint32_t a = FLOG_START; a < FLOG_END; a += NVM_ROW)
        nvm_cmd(NVMCTRL_CMD_ER, a);
    nvm_cmd(NVMCTRL_CMD_INVALL, FLOG_START);
    written = 0;
    in_page = 0;
    memset(page, 0xFF, sizeof page);
    flog_init();
}
