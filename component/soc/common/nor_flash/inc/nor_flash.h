/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef _NOR_FLASH_H_
#define _NOR_FLASH_H_

#include "ameba_soc.h"

/* ==========================================================================
 * WARNING: DO NOT modify FLASH_InitTypeDef (in ameba_spic.h).
 * flash_init_para is a ROM BSS symbol fixed at 0x20001000 and ROM code
 * accesses its fields by compile-time offsets. Adding or reordering fields
 * breaks ROM. All new per-device information MUST live in this file.
 * ========================================================================== */

/* --------------------------------------------------------------------------
 * JEDEC ID: variable-length prefix match.
 * There is deliberately NO id_mask - selectivity is expressed by length.
 * -------------------------------------------------------------------------- */
#define NOR_MAX_ID_LEN   3      /* only the 3 JEDEC bytes are read */

struct nor_flash_id {
	const u8 *bytes;
	u8        len;
};

/* len is derived by sizeof at compile time, so bytes and len can never
 * disagree. Byte order = the order the flash returns them for cmd 0x9F. */
#define NOR_ID(...)                               \
	{ .bytes = (const u8 []){ __VA_ARGS__ },       \
	  .len   = sizeof((u8 []){ __VA_ARGS__ }) }

/* --------------------------------------------------------------------------
 * Status-register access strategies.
 *
 * A strategy is the ATOMIC answer to "where is the QE bit and how are this
 * chip's status registers read and written". It must be atomic: the QE bit
 * location, whether SR2 exists, and how SR2 is written are three facets of
 * one decision. Setting them independently is how a chip ends up with QE in
 * the right place but a write that wipes SR2.
 *
 * Each strategy expands, in exactly one place (nor_flash_strategy.c), into
 * these four flash_init_para fields:
 *
 *     FLASH_QuadEn_bit      FLASH_Status2_exist
 *     FLASH_cmd_rd_status2  FLASH_cmd_wr_status2
 *
 * Those four are what ROM (FLASH_SetStatusBits) and the HAL (flash_api.c,
 * ameba_data_flash.c) consume, so getting them from one table keeps every
 * consumer consistent.
 *
 * A device selects its strategy directly in its table entry. Nothing is
 * probed from the chip - there is no SFDP path. A strategy that differs
 * across one vendor's parts is expressed with extra table entries, not with
 * code; see nor_flash_gd.c.
 * -------------------------------------------------------------------------- */
enum nor_qe_strategy {
	/* Value 0 = a table entry that forgot to set .qe. Rejected with an error
	 * rather than silently treated as a real strategy. */
	NOR_QE_UNSET = 0,

	/* QE = SR2 bit1. SR2 read with 0x35; a SR1 write must carry SR2 along
	 * in one 2-byte 0x01 command. Legacy FlashClass1 (Winbond template). */
	NOR_QE_SR2_BIT1,

	/* Same QE location, but SR2 is written on its own with 0x31 and a SR1
	 * write is a single byte. Needed by parts that reject the 2-byte 0x01
	 * form. Legacy FlashClass2 (GD >2MB). */
	NOR_QE_SR2_BIT1_WR31,

	/* QE = SR1 bit6, no SR2 at all. Legacy FlashClass3 / FlashClass6
	 * (MXIC template). */
	NOR_QE_SR1_BIT6,

	/* No QE bit - the chip is already quad-capable out of reset, or quad
	 * is not wanted. Legacy FlashClass4 (EON/ESMT). */
	NOR_QE_NONE,

	/* QE = SR2 bit7, SR2 accessed with 0x3F/0x3E. No part in the current
	 * BOM uses this; kept as the landing spot for future devices. */
	NOR_QE_SR2_BIT7,

	NOR_QE_STRATEGY_MAX
};

/* --------------------------------------------------------------------------
 * Which status register an operation targets.
 *
 * NOR_SR_NONE is not a register: it marks "this bit does not exist on this
 * device", which is why it must stay 0 so a zeroed nor_reg_bit means absent.
 *
 * NOR_CR is the third register, reached with 0x15/0x11. It is NOT part of any
 * strategy - SFDP does not describe it and its bit meanings differ per vendor
 * (DC bit on PUYA, L/H voltage switch on wide-VCC MXIC) - but the opcode pair
 * is universal, so it gets a fixed channel here.
 * -------------------------------------------------------------------------- */
enum nor_sr_reg {
	NOR_SR_NONE = 0,
	NOR_SR1,
	NOR_SR2,
	NOR_CR,
};

/* --------------------------------------------------------------------------
 * Register bit location, used for the DC bit.
 * reg:  enum nor_sr_reg; NOR_SR_NONE = the bit does not exist.
 * mask: the bit mask itself, e.g. BIT(1). Stored as a mask so it can be
 *       handed straight to nor_sr_set_bits().
 * -------------------------------------------------------------------------- */
struct nor_reg_bit {
	u8 reg;
	u8 mask;
};

/* --------------------------------------------------------------------------
 * Dummy cycles per read mode.
 *
 * One named field per SPI read mode instead of a bare array, so an entry reads
 * as what it is and a missing mode is obvious. Field order matches the SPIC
 * bit-mode indices (Spic1IOBitMode..Spic4IOBitMode) that FLASH_rd_dummy_cycle[]
 * is indexed by; nor_flash_hpm.c does the lookup.
 *
 * NOR_DUMMY_NA (0) means "not characterised / not applicable for this mode" and
 * the ROM template's baseline is kept. Use it rather than a bare 0 so an entry
 * distinguishes "measured as needing no dummy" from "unknown"; 1IO legitimately
 * needs 0 cycles, which is why the distinction matters.
 *
 * ROM baselines for reference: rd_1io = 0, rd_2o = 0x08, rd_2io = 0x04,
 * rd_4o = 0x08, rd_4io = 0x06 (FLASH_DM_CYCLE_* in ameba_spic.h).
 * -------------------------------------------------------------------------- */
#define NOR_DUMMY_NA   0    /* mode not characterised - keep the ROM baseline */

struct nor_dummy_set {
	u8 rd_1io;
	u8 rd_2o;
	u8 rd_2io;
	u8 rd_4o;
	u8 rd_4io;
};

/* --------------------------------------------------------------------------
 * Which transfer rate a caller is configuring for.
 *
 * The two rates have separate clock windows and separate dummy profiles, so the
 * caller has to say which one it is about to drive - nor_flash_apply_dc() cannot
 * infer it from the clock alone.
 * -------------------------------------------------------------------------- */
enum nor_rate {
	NOR_RATE_STR = 0,   /* Single Transfer Rate - data on one clock edge */
	NOR_RATE_DTR,       /* Double Transfer Rate - data on both edges (4D/8D) */
};

/* --------------------------------------------------------------------------
 * Dummy-cycle configuration for one transfer rate.
 *
 * A part has a clock window and two dummy-cycle profiles inside it:
 *
 *   dummy_def  the device's power-on default timing, valid up to
 *              clk_threshold_hz
 *   dummy_hpm  High Performance Mode, the faster timing the part accepts only
 *              once its DC bit is set. Required above clk_threshold_hz and
 *              usable up to clk_max_hz.
 *
 * That is exactly what the DC bit does: it switches the device between these
 * two profiles. SPIC and the device must be moved together or every read is
 * mis-sampled, which is why the threshold, both profiles and the bit that
 * selects them are described as one unit.
 *
 * clk_max_hz is the part's ceiling in this mode - above it no dummy count
 * helps and the clock itself has to come down. 0 means unknown/unlimited.
 * clk_threshold_hz == 0 means the part has no HPM requirement at all and
 * nor_flash_apply_dc() leaves it alone.
 * -------------------------------------------------------------------------- */
struct nor_dummy_cfg {
	u32 clk_threshold_hz;           /* above this clk, HPM is required; 0 = never */
	u32 clk_max_hz;                 /* ceiling for this transfer rate; 0 = unknown */
	struct nor_dummy_set dummy_def; /* power-on default profile */
	struct nor_dummy_set dummy_hpm; /* High Performance Mode profile (DC bit set) */
};

/* There is deliberately NO shorthand macro for "4IO only". Spell every mode out
 * in a vendor entry: a reader has to be able to tell "this mode needs 8 cycles"
 * from "nobody measured this mode", and a macro that fills one field and leaves
 * the rest implicitly zero hides exactly that difference. */

/* --------------------------------------------------------------------------
 * Block-protection description, for nor_flash_unlock_all().
 *
 * The generic code in nor_flash_lock.c does all the work; a device only states
 * WHERE its protection bits are. That keeps the bit arithmetic in one testable
 * place instead of once per vendor.
 *
 * bp_mask is the set of BP bits in SR1. On the parts seen so far these are
 * contiguous from bit2 up - PUYA is BP0..BP4 = bits 2..6, i.e. 0x7C - but the
 * mask is stored whole rather than as (shift, count) so a part with a scattered
 * layout can still be described.
 *
 * WHAT MUST NOT BE IN bp_mask, because clearing protection must never touch
 * them:
 *   - SR1 bit7 SRP0 and SR2 bit0 SRP1. Together these select the status-register
 *     protect mode, and 0b11 is PERMANENT LOCK - irreversible, the device can
 *     never be written again. nor_flash_unlock_all() only ever clears bits, so
 *     it cannot set that combination, but a bp_mask that wrongly included SRP0
 *     would clear it and change a configured protection mode behind the caller's
 *     back.
 *   - SR2 bit6 CMP, which inverts the meaning of the BP bits. Clearing BP with
 *     CMP=1 protects the complement, i.e. the whole chip minus nothing. Listed
 *     in cmp so unlock_all can clear it too, deliberately and visibly.
 *   - The CR WPS bit, which switches the part from BP range protection to
 *     per-block protection. Recorded in wps so the generic code can check it and
 *     refuse rather than silently fail to unlock anything.
 * -------------------------------------------------------------------------- */
struct nor_bp_info {
	u8 bp_mask;                 /* BP bits within SR1, e.g. 0x7C for BP0..BP4 */
	struct nor_reg_bit cmp;     /* complement bit; NOR_SR_NONE if none */
	struct nor_reg_bit wps;     /* per-block-protect select; NOR_SR_NONE if none */
};

/* --------------------------------------------------------------------------
 * Chip-select timing requirements of the fitted flash, in NANOSECONDS as printed
 * in the datasheet. A 0 field means "not stated": flash_nor_get_cs_timing() then
 * reports the common worst case for that field instead.
 *
 * Nanoseconds rather than cycles on purpose: only the flash knows what it needs,
 * only ameba_flashclk.c knows how fast SPIC ends up running, so the conversion
 * and the TPR0/TPR1 write stay on the SPIC side.
 *
 *   setup_ns    tSLCH / tCSS   CS low to first SCLK edge
 *   hold_ns     tCHSH          last SCLK edge to CS high
 *   cs_high_ns  tSHSL / tCSH   CS high between two commands
 * -------------------------------------------------------------------------- */
struct nor_cs_timing {
	u16 setup_ns;
	u16 hold_ns;
	u16 cs_high_ns;
};

/* --------------------------------------------------------------------------
 * Per-device operations. Any member may be NULL.
 *
 * There is deliberately NO hook for choosing a strategy. A strategy that
 * varies across a vendor's parts is expressed by adding more table entries:
 * list the specific IDs, then let a shorter entry catch the rest. See
 * nor_flash_gd.c, where a per-density rule is written that way.
 *
 * init() runs immediately after the device is matched, BEFORE the strategy is
 * applied. flash_init_para holds the template ROM boot left there (this driver
 * does not reload it - see flash_nor_get_vendor()), so this is the place for
 * parameter fixups that the strategy must not undo and that later stages should
 * build on - a wrong erase or power-down opcode, a read opcode ROM got wrong for
 * this part, a baseline dummy-cycle entry. Prefer it over late_init() for
 * anything purely parametric, because a value set here is visible to every stage
 * that follows.
 *
 * Do NOT issue flash commands from init(): the device has only just been
 * identified and its status-register access rules are not established until
 * the strategy runs, so nor_sr_*() would use the ROM template's opcodes rather
 * than this part's. Drive the device from late_init() instead.
 *
 * late_init() runs at the end of flash_nor_get_vendor(). It receives
 * flash_init_para so it can both patch parameters and drive the device:
 *
 *   - override a field the ROM template got wrong for this part: an erase or
 *     power-down opcode, a read opcode, a dummy-cycle entry, addr_phase_len...
 *   - issue register writes for device state that is independent of clock and
 *     IO mode, such as the wide-VCC voltage-range switch.
 *
 * On the parameter side this is an escape hatch, not the normal path: the ROM
 * template already covers every NOR opcode (see nor_flash_strategy.c), so no
 * device in the current table needs to touch one. What IS device-specific -
 * the four status-register fields - comes from the strategy, so do not set
 * those here or the two sources will disagree.
 *
 * post_quad() runs at the end of nor_flash_quad_enable(), i.e. AFTER the QE bit
 * has been written, and only when quad was actually requested. It exists for
 * device state that a QE write can disturb.
 *
 * The case that needs it is the wide-VCC MXIC L/H bit: that part has no SR2, so
 * its QE write is a 1-byte 0x01, and on parts of this family a short WRSR
 * reloads the configuration register from its defaults - taking L/H with it.
 * Setting L/H from late_init() would therefore be undone moments later. Doing it
 * from post_quad() instead means the last write to reach the chip is the 3-byte
 * one that carries SR1 (QE included, read back first) AND both CR bytes, so
 * neither bit can clobber the other.
 *
 * The QE write itself deliberately stays in nor_flash_quad_enable(): it is
 * strategy-driven and common to every device, and folding a vendor's register
 * layout into it would put the QE location back in two places.
 *
 * Writing registers from late_init()/post_quad() is safe with respect to XIP:
 * SPIC still runs the ROM 1IO auto-read setup at this point, and
 * FLASH_RxCmd()/FLASH_SetStatus() each enter and leave user mode on their own.
 * Interrupts must already be off - see the warning above nor_sr_read().
 * -------------------------------------------------------------------------- */
struct nor_flash_dev;

struct nor_ops {
	void (*init)(struct nor_flash_dev *dev);       /* after match, before strategy */
	void (*late_init)(struct nor_flash_dev *dev);  /* after strategy, may touch the device */
	void (*post_quad)(struct nor_flash_dev *dev);  /* after the QE write, if quad was requested */
};

/* --------------------------------------------------------------------------
 * Device descriptor.
 *
 * dc_bit sits here rather than inside the per-rate configs because one bit
 * selects the HPM profile for BOTH transfer rates - it is a property of the
 * device, not of the rate it happens to be driven at.
 *
 * The dtr member exists only under CONFIG_NOR_FLASH_DTR, so a board that never
 * runs a 4D/8D mode does not carry the data. Vendor entries must bracket their
 * .dtr initializer with the same guard - see the note below the struct.
 *
 * DTR needs roughly twice the STR dummy count at the same clock; the two sets
 * must never be copied from one another.
 * -------------------------------------------------------------------------- */
struct nor_flash_desc {
	const char *name;                  /* for log only */
	struct nor_flash_id id;
	u8 qe;                             /* enum nor_qe_strategy */
	struct nor_reg_bit dc_bit;         /* selects def/hpm; NOR_SR_NONE = no DC bit */
	struct nor_bp_info bp;             /* protection bits; all-zero = unlock_all unsupported */
	struct nor_cs_timing cs;           /* CS setup/hold/high requirements; all-zero = none stated */
	struct nor_dummy_cfg str;          /* Single Transfer Rate */
#if defined(CONFIG_NOR_FLASH_DTR)
	struct nor_dummy_cfg dtr;          /* Double Transfer Rate; all-zero = not characterised */
#endif
	const struct nor_ops *ops;         /* NULL = no private logic */
};

/* --------------------------------------------------------------------------
 * One physical flash, and how to reach it.
 *
 * Nothing in this module names a SPIC: every access goes through the para and
 * the three ROM-style access functions below, so one copy of the code drives
 * any number of flashes. The SoC provides one instance per flash - the boot
 * flash is xip_flash (nor_flash_dev.c), a second flash on another SPIC is
 * defined next to the code that owns that SPIC. para, rx_cmd, set_status and
 * init are the only members the owner fills in; the rest is run-time state
 * written by nor_flash_get_vendor().
 *
 * The run-time state is RAM on purpose: the SRAM-only retry path must not read
 * the XIP device table.
 * -------------------------------------------------------------------------- */
struct nor_flash_dev {
	FLASH_InitTypeDef *para;                          /* this flash's parameters (flash_init_para for the boot flash) */
	void (*rx_cmd)(u8 cmd, u32 read_len, u8 *data);   /* FLASH_RxCmd() equivalent for this SPIC */
	void (*set_status)(u8 cmd, u32 len, u8 *status);  /* FLASH_SetStatus() equivalent */
	u8(*init)(u8 spic_bitmode);                       /* FLASH_Init() equivalent */

	const struct nor_flash_desc *desc;                /* matched device, NULL until nor_flash_get_vendor() */
	struct nor_cs_timing cs;                          /* copy of desc->cs */
	struct {                                          /* copy of what the retry path needs from desc */
		u32 clk_threshold_hz;
		u32 clk_max_hz;
		struct nor_dummy_set dummy_def;
		struct nor_dummy_set dummy_hpm;
		struct nor_reg_bit dc_bit;
		u8 valid;                                 /* STR characterised: threshold or ceiling known */
		u8 hpm;                                   /* DC bit currently set on the device = HPM dummy profile in use */
	} str;
};

/* The boot flash. */
extern struct nor_flash_dev xip_flash;

#if defined(CONFIG_SECOND_FLASH_NOR)
/* The second flash, on its own SPIC. */
extern struct nor_flash_dev data_flash;
#endif

/* A vendor entry that characterises DTR brackets the member directly:
 *
 *     #if defined(CONFIG_NOR_FLASH_DTR)
 *         .dtr = {
 *             .clk_threshold_hz = 80 * MHZ_TICK_CNT,
 *             .dummy_hpm = { NOR_DUMMY_NA, NOR_DUMMY_NA, 8, NOR_DUMMY_NA, 0x14 },
 *         },
 *     #endif
 *
 * A NOR_DTR_CFG(...) wrapper macro was tried and rejected: passing designated
 * initializers as macro arguments is valid C and compiles, but CppCheck's
 * parser rejects it with a syntaxError, and CppCheck gates the pre-commit hook.
 * The plain #if is uglier in the table and survives the toolchain. */

/* --------------------------------------------------------------------------
 * Vendor table section. Each vendor .c drops its own nor_flash_desc[] in
 * here and the linker concatenates them; there is deliberately NO central
 * table and NO end marker - the count comes from the section bounds.
 *
 * The section symbols are defined in ameba_img1_all.ld.
 * -------------------------------------------------------------------------- */
/* __used__ is required, not decorative: the tables are static and referenced
 * by no symbol, so the compiler would discard them before the linker's KEEP()
 * ever applied. Both are needed - one stops the compiler, one stops
 * --gc-sections. Losing them empties the section and silently unmatches every
 * device. */
#define NOR_FLASH_TABLE    SECTION(".nor.flash.table.data") __attribute__((__used__))

extern u8 __nor_flash_table_start__[], __nor_flash_table_end__[];

/* The fallback device, used when no table entry matches the JEDEC ID. Defined in
 * nor_flash_generic.c and deliberately NOT part of the section above, so it can
 * never shadow a real entry regardless of link order. nor_flash_match() returns
 * it directly, which is why no code outside that function needs to special-case
 * an unknown part. */
extern const struct nor_flash_desc nor_flash_generic_dev;

/* --------------------------------------------------------------------------
 * Generic status-register API. Every access goes through here: QE, the DC
 * bit, the wide-VCC switch, and anything added later.
 *
 * reg is an enum nor_sr_reg.
 *
 * The SR1/SR2 opcodes and the "must a SR1 write carry SR2" rule come from
 * flash_init_para, i.e. from the device's strategy.
 *
 * set_bits/clear_bits are read-modify-write and SKIP the write entirely when
 * the bits already hold the wanted value. That matters: it keeps them
 * idempotent, and it keeps a narrow SR1 write from disturbing a chip whose
 * configuration register shares the same write command.
 *
 * nor_sr_read() VALIDATES what it reads rather than trusting the bus: the ROM
 * transfer helpers return void, so a chip that does not respond leaves stale
 * or floating data in the buffer with no error reported. A read-modify-write
 * built on such a value would write a garbage byte back into a status
 * register. See the implementation for what is checked.
 *
 * Block-protection bits are never touched by any of these.
 *
 * ##########################################################################
 * # THE CALLER MUST HAVE INTERRUPTS DISABLED.
 * #
 * # These put SPIC into user mode, during which XIP fetch is unavailable.
 * # Any interrupt taken in that window whose handler is in flash - which is
 * # every handler not explicitly placed in SRAM - hardfaults.
 * #
 * # In the boot path flash_highspeed_setup() already wraps everything in
 * # irq_disable_save(). Anywhere else the caller is responsible: use
 * # FLASH_Write_Lock() / FLASH_Write_Unlock(), which disable interrupts AND
 * # take the cross-core IPC_SEM_FLASH semaphore, not a bare
 * # irq_disable_save() - on a dual-core part the other core can be mid-XIP.
 * ##########################################################################
 * -------------------------------------------------------------------------- */
int nor_sr_read(struct nor_flash_dev *dev, u8 reg, u8 *val);
int nor_sr_set_bits(struct nor_flash_dev *dev, u8 reg, u8 mask);
int nor_sr_clear_bits(struct nor_flash_dev *dev, u8 reg, u8 mask);

/* CR opcodes, exposed for the rare hook that must access the configuration
 * register in a shape the generic API cannot express - see nor_flash_mxic.c. */
#define NOR_CMD_RD_CR    0x15
#define NOR_CMD_WR_CR    0x11

/* --------------------------------------------------------------------------
 * ENTRY POINTS.
 *
 * The flow is owned by ameba_flashclk.c, which is NOT part of this module and is
 * built either way. It calls the four flash_nor_* functions declared in
 * ameba_nor_flash.h, which this module implements in place of
 * fwlib/ram_km4tz/ameba_nor_flash.c:
 *
 *   flash_highspeed_setup()               ameba_flashclk.c
 *     irq_disable_save()
 *     flash_nor_get_vendor()              -> nor_flash_probe.c  (ID, strategy)
 *     flash_nor_set_status_register()     -> nor_flash_probe.c  (QE, if quad)
 *     FLASH_PLLGet_ClockDiv()             ameba_flashclk.c
 *     flash_rx_mode_switch(mode, clk)     ameba_flashclk.c
 *       loop, degrading mode on failure:
 *         flash_nor_set_hpm_mode(mode, clk) -> nor_flash_hpm.c (dummy only, no register)
 *         FLASH_Init(mode) + verify
 *     flash_handshake_highspeed()         ameba_flashclk.c
 *       flash_nor_set_dc(clk)             -> nor_flash_hpm.c (DC bit, at most one write)
 *     irq_enable_restore()
 *
 * Everything below is what this module adds on top, for callers that want more
 * than the boot flow needs. All of it requires interrupts to be off - see the
 * warning block above nor_sr_read().
 * -------------------------------------------------------------------------- */

/* Program the dummy cycles, and the device's DC bit, for running at clk_hz in
 * the given transfer rate.
 *
 * ALWAYS writes FLASH_rd_dummy_cycle[] for every mode the part characterises -
 * dummy_def at or below the part's threshold, dummy_hpm above it. It does not
 * rely on the ROM template already holding the right default: that happens to
 * be true for the parts in the table today, but a part whose power-on timing
 * differs from the ROM baseline would otherwise be left mis-timed.
 *
 * The DC bit is only touched when the profile actually changes: set entering
 * HPM, cleared going back to the default profile, untouched on a part that has
 * no DC bit. SPIC and the device always move together.
 *
 * rate selects which of the device's two configs applies. Returns RTK_FAIL when
 * no device matched or the requested rate is not characterised for it - notably
 * asking for NOR_RATE_DTR on a part with no DTR data, where programming
 * anything would be a guess.
 *
 * NOT part of the boot flow: it can call FLASH_Init(), so use it only after boot.
 * Boot uses flash_nor_set_hpm_mode() and flash_nor_set_dc(). */
int nor_flash_apply_dc(struct nor_flash_dev *dev, enum nor_rate rate, u32 clk_hz);

/* Set the QE bit where this device's strategy says it lives. Returns
 * RTK_SUCCESS when the device has no QE bit (nothing to do is success). */
int nor_flash_quad_enable(struct nor_flash_dev *dev);

/* Report where the QE bit lives on the current device, as a (register, mask)
 * pair, by unpacking flash_init_para.FLASH_QuadEn_bit.
 *
 * Requires the strategy to have been applied already, i.e. any time after
 * flash_nor_get_vendor(). Fails only on a NULL argument. qe->reg == NOR_SR_NONE
 * on success means the part genuinely has no QE bit (NOR_QE_NONE), which is a
 * valid configuration rather than an error. */
int nor_flash_qe_bit(struct nor_flash_dev *dev, struct nor_reg_bit *qe);

/* Translate one enum nor_qe_strategy into the four flash_init_para fields that
 * describe how this chip's status registers are reached. After this call
 * flash_init_para carries all of it, and QE / DC-bit / block-protection code
 * reads it from there - there is no second copy.
 *
 * Called by flash_nor_get_vendor(); no other caller should need it. Returns
 * RTK_FAIL when the table entry named no valid strategy, which is a build-time
 * mistake in a vendor file. */
int nor_flash_apply_strategy(struct nor_flash_dev *dev, u8 strategy);

/* Copy what the SRAM-only retry path needs (DC bit location and the STR clock
 * window and dummy profiles) out of the XIP-resident device table into RAM.
 * Called once by flash_nor_get_vendor(). nor_flash_apply_dc(NOR_RATE_STR, ...)
 * reads only this copy, because flash_rx_mode_switch() calls it again after a
 * failed read-mode probe, when SPIC is in the failed mode and XIP is unreliable. */
void nor_flash_hpm_cache_fill(struct nor_flash_dev *dev);

/* Read the DC bit once and record it in dev->str.hpm. Read only. Called by
 * flash_nor_get_vendor() right after nor_flash_hpm_cache_fill(). */
void nor_flash_read_dc(struct nor_flash_dev *dev);

/* The device flash_nor_get_vendor() matched - the generic fallback if the ID
 * matched no table entry. NULL only before it has run. */
const struct nor_flash_desc *nor_flash_cur_dev(struct nor_flash_dev *dev);

/* The boot flow, for any flash. flash_nor_*() in ameba_nor_flash.h are these
 * called on xip_flash. */
void nor_flash_get_vendor(struct nor_flash_dev *dev);
void nor_flash_set_qe(struct nor_flash_dev *dev, u32 read_mode);
void nor_flash_get_cs_timing(struct nor_flash_dev *dev, u32 *tcss_ns, u32 *tchsh_ns, u32 *tshsl_ns);
int nor_flash_check_clk(struct nor_flash_dev *dev, u32 flash_clk);
int nor_flash_set_dc(struct nor_flash_dev *dev, u32 flash_clk);
void nor_flash_set_default_dummy(struct nor_flash_dev *dev);

/* Clear every block-protection bit, making the whole device writable.
 *
 * NOT CALLED FROM flash_nor_get_vendor() OR ANY BOOT PATH, by design. The bootloader
 * only reads flash, so it has no reason to change protection, and a driver that
 * silently unlocked every part at power-on would remove protection a product
 * deliberately configured. This exists for factory provisioning and recovery
 * tooling, which must call it explicitly.
 *
 * Only ever CLEARS bits - BP, and CMP if the device has one. It never writes
 * SRP0/SRP1, so it cannot put a device into the irreversible permanent-lock
 * state. Refuses with RTK_FAIL when the device sets WPS (per-block protection),
 * where clearing BP would not actually unlock anything.
 *
 * CALLER MUST DISABLE INTERRUPTS - see the warning block above nor_sr_read().
 * Being an image2 / tooling entry point, this one is normally reached with
 * interrupts ON, so wrap it:
 *
 *     FLASH_Write_Lock();
 *     ret = nor_flash_unlock_all();
 *     FLASH_Write_Unlock();
 *
 * Returns RTK_SUCCESS when the device ends up fully unlocked, including the case
 * where it already was. RTK_FAIL if the device declares no bp info, if WPS is
 * set, or if the registers did not read back as expected. */
int nor_flash_unlock_all(struct nor_flash_dev *dev);

/* Report whether any block-protection bit is currently set.
 *
 * Read-only, but NOT free of side effects on SPIC: it issues a status read, so
 * CALLER MUST DISABLE INTERRUPTS exactly as for nor_flash_unlock_all() above.
 *
 * *locked is set to 1 when protection is active. Returns RTK_FAIL if the device
 * declares no bp info or the status register could not be read. */
int nor_flash_is_locked(struct nor_flash_dev *dev, u8 *locked);


#endif /* _NOR_FLASH_H_ */
