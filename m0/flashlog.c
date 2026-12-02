/* flashlog on the SAMD21's NVM controller (datasheet 22): manual page
 * writes (CTRLB.MANW), a 64-byte page buffer loaded by writing to the
 * flash addresses themselves, the WP command to program it, ER to erase
 * a 256-byte row (4 pages). The CPU stalls on flash fetches while a page
 * is programmed (~2.5 ms) or a row erased (~6 ms), which nothing here
 * minds.
 *
 * A ring of pages. Records are gathered four at a time (one page) in RAM
 * and each page is programmed once after erase. Whenever the write
 * position finishes a row, the row after it is erased, dropping the oldest
 * 16 records if the ring has wrapped. So there is always an erased gap
 * just ahead of the newest page, which is how start-up finds its place:
 * the newest page is the used one just before the gap, the oldest the
 * first used one after it. Losing power loses at most the last three
 * records.
 *
 * A page is "used" when its first record is; a page written early by
 * flog_flush (before a download) has erased slots after its records,
 * which readers skip (flags 0xFF). */
#include <string.h>
#include "../bare/flashlog.h"
#include "../lib/lf_radio/src/samd21_regs.h"

#define FLOG_START 0x20000u
#define FLOG_END   0x40000u
#define PER_PAGE   (NVM_PAGE / sizeof(flog_rec))           /* 4  */
#define PAGES_ROW  (NVM_ROW / NVM_PAGE)                    /* 4  */
#define NPAGES     ((FLOG_END - FLOG_START) / NVM_PAGE)    /* 2048 */
_Static_assert(sizeof(flog_rec) == 16, "flog_rec must be 16 bytes");

static const flog_rec *const flash = (const flog_rec *)FLOG_START;
static uint16_t head;                   /* next page to write              */
static uint16_t oldest;                 /* first used page; == head: empty */
static flog_rec page[PER_PAGE];
static uint8_t in_page;                 /* records waiting in RAM          */

static void nvm_wait(void) { while (!(NVMCTRL_INTFLAG & NVMCTRL_INTFLAG_READY)) { } }

static void nvm_cmd(uint16_t cmd, uint32_t addr)
{
    nvm_wait();
    NVMCTRL_STATUS = 0x1E;                  /* clear old error flags        */
    NVMCTRL_ADDR = addr >> 1;               /* in 16-bit words              */
    NVMCTRL_CTRLA = cmd;
    nvm_wait();
}

static uint32_t page_addr(uint16_t p) { return FLOG_START + (uint32_t)p * NVM_PAGE; }
static int used(uint16_t p) { return flash[(uint32_t)p * PER_PAGE].flags != 0xFF; }
static uint16_t next(uint16_t p) { return (uint16_t)((p + 1) % NPAGES); }
static uint16_t npages_used(void) { return (uint16_t)((head + NPAGES - oldest) % NPAGES); }

/* Erase the row starting at page r; if it held the oldest pages, the
 * oldest moves to the row after it. Called only when the log holds data
 * (just after a page write), so oldest == r here means "the oldest is in
 * this row", not "empty". */
static void erase_row(uint16_t r)
{
    if ((uint16_t)((oldest + NPAGES - r) % NPAGES) < PAGES_ROW)
        oldest = (uint16_t)((r + PAGES_ROW) % NPAGES);
    nvm_cmd(NVMCTRL_CMD_ER, page_addr(r));
    nvm_cmd(NVMCTRL_CMD_INVALL, page_addr(r));
}

static void write_page(void)
{
    uint32_t addr = page_addr(head);
    const uint32_t *src = (const uint32_t *)page;
    volatile uint32_t *dst = (volatile uint32_t *)addr;
    NVMCTRL_CTRLB |= NVMCTRL_CTRLB_MANW;
    nvm_cmd(NVMCTRL_CMD_PBC, addr);
    for (unsigned i = 0; i < NVM_PAGE / 4; i++) dst[i] = src[i];
    nvm_cmd(NVMCTRL_CMD_WP, addr);
    nvm_cmd(NVMCTRL_CMD_INVALL, addr);      /* reads see the new data       */
    head = next(head);
    if (head % PAGES_ROW == 0) erase_row(head);   /* keep the gap ahead     */
    in_page = 0;
    memset(page, 0xFF, sizeof page);
}

void flog_init(void)
{
    uint16_t p, gap = NPAGES, last_session = 0;
    flog_rec s;
    memset(page, 0xFF, sizeof page);
    in_page = 0;
    /* the newest page: a used page followed by an unused one */
    for (p = 0; p < NPAGES; p++)
        if (used(p) && !used(next(p))) { gap = next(p); break; }
    if (gap == NPAGES) {                    /* empty, or full with no gap   */
        head = oldest = 0;
        if (used(0)) {                      /* full (an older, non-ring log) */
            head = oldest = 0;
            nvm_cmd(NVMCTRL_CMD_ER, page_addr(0));
            nvm_cmd(NVMCTRL_CMD_INVALL, page_addr(0));
            oldest = PAGES_ROW;             /* everything after row 0 */
        }
    } else {
        head = gap;
        /* if head is mid-row, the rest of its row is erased already; if it
         * is at a row start, make sure that row is (power lost in between) */
        if (head % PAGES_ROW == 0 && used(next(head))) erase_row(head);
        oldest = head;
        for (p = next(head); p != head; p = next(p))
            if (used(p)) { oldest = p; break; }
        if (oldest == head) oldest = head;  /* only the gap's own row: empty */
    }
    /* the newest session number, to count on from */
    for (p = oldest; p != head; p = next(p))
        for (unsigned i = 0; i < PER_PAGE; i++) {
            const flog_rec *r = &flash[(uint32_t)p * PER_PAGE + i];
            if (r->flags != 0xFF && (r->flags & FLOG_SESSION)) last_session = r->seq;
        }
    memset(&s, 0, sizeof s);
    s.flags = FLOG_SESSION;
    s.seq = (uint8_t)(last_session + 1);
    flog_add(&s);
}

int flog_add(const flog_rec *r)
{
    page[in_page++] = *r;
    if (in_page == PER_PAGE) write_page();
    return 0;
}

void flog_flush(void)
{
    if (in_page) write_page();              /* the rest of the page stays 0xFF */
}

uint16_t flog_count(void) { return (uint16_t)(npages_used() * PER_PAGE + in_page); }
uint16_t flog_capacity(void) { return (uint16_t)((NPAGES - PAGES_ROW) * PER_PAGE); }

/* Record i counting from the oldest; 0 past the end. May be an erased
 * slot (flags 0xFF) in a page written early. */
const flog_rec *flog_get(uint16_t i)
{
    uint16_t n = (uint16_t)(npages_used() * PER_PAGE);
    if (i < n) {
        uint16_t p = (uint16_t)((oldest + i / PER_PAGE) % NPAGES);
        return &flash[(uint32_t)p * PER_PAGE + i % PER_PAGE];
    }
    if (i < n + in_page) return &page[i - n];
    return 0;
}

void flog_clear(void)
{
    for (uint32_t a = FLOG_START; a < FLOG_END; a += NVM_ROW)
        nvm_cmd(NVMCTRL_CMD_ER, a);
    nvm_cmd(NVMCTRL_CMD_INVALL, FLOG_START);
    flog_init();
}
