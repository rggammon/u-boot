// SPDX-License-Identifier: GPL-2.0+
/*
 * Booting the vendor firmware left on a GM8126 camera's flash, the way the
 * vendor's BurnIn stage does (TRENDnet TV-IP862IC GPL release,
 * burnin_sdk1.1/burnin/code/00_main/00_main.c: boot_load_image() and
 * boot_func()):
 *
 * - the system header's Linux address is at +0x14;
 * - an image there starts with a 256-byte header: magic 0x805A474D, the
 *   size at +8, a name at +16;
 * - the vendor stores every 32-bit word byte-swapped (the mask ROM reads
 *   the flash in 32-bit frames), so the header and body are swapped back;
 * - the body goes to 0x2800000 and is entered with no arguments.
 */

#include <common.h>
#include <command.h>
#include <cpu_func.h>
#include <spi_flash.h>
#include <asm/arch/gm8126.h>
#include <asm/byteorder.h>
#include <asm/io.h>
#include <linux/bitops.h>
#include <linux/kernel.h>

#define VENDOR_HDR_LINUX	0x14
#define VENDOR_IMAGE_MAGIC	0x805a474d
#define VENDOR_IMAGE_HDR	0x100
#define VENDOR_LOAD_ADDR	0x02800000
/* BurnIn's LINUX_KERNEL_SIZE */
#define VENDOR_IMAGE_MAX	0x00d00000

static void swap32_range(u32 *p, ulong words)
{
	while (words--) {
		*p = swab32(*p);
		p++;
	}
}

static int do_swap32(struct cmd_tbl *cmdtp, int flag, int argc,
		     char *const argv[])
{
	ulong addr, len;

	if (argc != 3)
		return CMD_RET_USAGE;
	addr = hextoul(argv[1], NULL);
	len = hextoul(argv[2], NULL);
	if (addr & 3) {
		printf("swap32: 0x%lx is not word aligned\n", addr);
		return CMD_RET_FAILURE;
	}
	swap32_range((u32 *)addr, DIV_ROUND_UP(len, 4));
	return CMD_RET_SUCCESS;
}

U_BOOT_CMD(swap32, 3, 0, do_swap32,
	   "byte-swap every 32-bit word of a memory range",
	   "addr len  - in hex; len is rounded up to whole words");

/* Read from the flash and swap back to the order the CPU wants */
static int vendor_read(struct spi_flash *flash, u32 off, u32 len, void *buf)
{
	if (spi_flash_read(flash, off, len, buf)) {
		printf("bootvendor: reading 0x%x bytes at 0x%x failed\n",
		       len, off);
		return -1;
	}
	swap32_range(buf, len / 4);
	return 0;
}

static int do_bootvendor(struct cmd_tbl *cmdtp, int flag, int argc,
			 char *const argv[])
{
	u32 hdr[VENDOR_IMAGE_HDR / 4];
	struct spi_flash *flash;
	void (*entry)(int, int, int);
	u32 off, size;

	flash = spi_flash_probe(CONFIG_SF_DEFAULT_BUS, CONFIG_SF_DEFAULT_CS,
				CONFIG_SF_DEFAULT_SPEED, CONFIG_SF_DEFAULT_MODE);
	if (!flash) {
		printf("bootvendor: no SPI flash\n");
		return CMD_RET_FAILURE;
	}

	if (argc > 1) {
		off = hextoul(argv[1], NULL);
	} else {
		if (vendor_read(flash, VENDOR_HDR_LINUX, 4, hdr))
			goto fail;
		off = hdr[0];
	}
	if (off & 0xfff || off >= flash->size) {
		printf("bootvendor: 0x%x is not an image address\n", off);
		goto fail;
	}

	if (vendor_read(flash, off, sizeof(hdr), hdr))
		goto fail;
	if (hdr[0] != VENDOR_IMAGE_MAGIC) {
		printf("bootvendor: no vendor image at 0x%x (magic %08x)\n",
		       off, hdr[0]);
		goto fail;
	}
	size = ALIGN(hdr[2], 4);
	if (!size || size > VENDOR_IMAGE_MAX ||
	    off + VENDOR_IMAGE_HDR + size > flash->size) {
		printf("bootvendor: bad image size 0x%x at 0x%x\n", hdr[2], off);
		goto fail;
	}

	printf("bootvendor: \"%.16s\", %u bytes at 0x%x, to 0x%x\n",
	       (char *)&hdr[4], size, off, VENDOR_LOAD_ADDR);
	if (vendor_read(flash, off + VENDOR_IMAGE_HDR, size,
			(void *)VENDOR_LOAD_ADDR))
		goto fail;
	spi_flash_free(flash);

	/*
	 * What the vendor's BurnIn leaves in the PMU that its 2.6.28 kernel
	 * relies on but doesn't set itself. Measured on a TV-IP862IC: the PMU
	 * after BurnIn, after OpenIPC's nsboot and U-Boot, and after the stock
	 * kernel. Without SCR (0x6C) bit 19 clear, the kernel's MAC receives
	 * nothing; the others are BurnIn's values, kept for the rest of it.
	 */
	clrbits_le32(GM_PMU_REG(0x6C), BIT(19));
	writel(0x13244104, GM_PMU_REG(0x70));
	clrsetbits_le32(GM_PMU_CLK_DIV1, BIT(25) | 0xf, 3);
	setbits_le32(GM_PMU_REG(0x50), 0x0000c000);
	setbits_le32(GM_PMU_REG(0x60), BIT(18));

	/*
	 * GPIO0 pin 19 is an active-low reset: the vendor's nsboot pulses it
	 * and leaves it an output, high. The stock watchDog daemon later
	 * makes it an output without setting its level, so with the data
	 * bit left at 0 it holds that reset low and the board hard-hangs
	 * within seconds. Data first, then direction, so it never dips low.
	 */
	writel(BIT(19), GM_GPIO0_BASE + GM_GPIO_SET);
	setbits_le32(GM_GPIO0_BASE + GM_GPIO_DIR, BIT(19));

	/* As BurnIn's jmp_code(): caches and MMU off, no ATAGs, no machine */
	cleanup_before_linux();
	entry = (void *)VENDOR_LOAD_ADDR;
	entry(0, 0, 0);
	return CMD_RET_FAILURE;

fail:
	spi_flash_free(flash);
	return CMD_RET_FAILURE;
}

U_BOOT_CMD(bootvendor, 2, 0, do_bootvendor,
	   "boot the vendor firmware the way its BurnIn stage does",
	   "[offset]  - image header in the flash; default: the system header's\n"
	   "            Linux address (+0x14)");
