// SPDX-License-Identifier: GPL-2.0+
/*
 * Grain Media GM8126 camera boards, after the GM8136 SDK's U-Boot 2013.01
 * (board/gm/gm8126/gm8126.c).
 */

#include <common.h>
#include <env.h>
#include <init.h>
#include <net.h>
#include <netdev.h>
#include <openipc.h>
#include <asm/global_data.h>
#include <asm/io.h>
#include <asm/arch/gm8126.h>
#include <linux/delay.h>
#include <linux/sizes.h>

DECLARE_GLOBAL_DATA_PTR;

int board_init(void)
{
	gd->bd->bi_boot_params = GM_DDR_BASE + 0x100;
	return 0;
}

int misc_init_r(void)
{
	char buf[16];

	if (!env_get("osmem")) {
		sprintf(buf, "%luM", (ulong)(gd->ram_size / SZ_1M));
		env_set("osmem", buf);
	}
	return openipc_helper();
}

#ifdef CONFIG_FTSDC010
#include <mmc.h>
#include <faraday/ftsdc010.h>

/*
 * The SD slot, as the GM8126 Linux port sets it up (clk-gm8126.c,
 * gm8126.dtsi): the CD/CLK/CMD pins (PMU 0x58 bits 28:26) and the data
 * pins (0x5C, 0x55), the controller's AHB and APB clocks, and the
 * vendor's 100 MHz source: PLL1 / 8 (PMU 0x74 bits 3:0 = 7), / 9 above
 * 800 MHz. The card gets at most 25 MHz.
 */
int board_mmc_init(struct bd_info *bis)
{
	ulong p1 = gm_pll1_hz();
	u32 div = p1 > 800000000 ? 8 : 7;

	setbits_le32(GM_PMU_PINMUX2, 0x1c000000);
	setbits_le32(GM_PMU_PINMUX3, 0x00000055);
	clrbits_le32(GM_PMU_GATE_AHB, BIT(12));
	clrbits_le32(GM_PMU_GATE_APB, BIT(8));
	clrsetbits_le32(GM_PMU_CLK_DIV1, 0xf, div);

	return ftsdc010_mmc_init_legacy((void __iomem *)GM_SDC_BASE,
					p1 / (div + 1), 25000000, 4, 0);
}
#endif

#ifdef CONFIG_FTMAC110
/*
 * The internal PHY, as the vendor's board_pmu_eth_init(): its power and
 * clock, 25 MHz from PLL1, the LED pins, and its reset.
 */
int board_eth_init(struct bd_info *bis)
{
	u32 mhz = gm_pll1_hz() / 1000000;

	setbits_le32(GM_PMU_MAC, BIT(10) | BIT(18));
	clrbits_le32(GM_PMU_GATE_AHB, BIT(8) | BIT(10));
	mdelay(60);
	writel(0x0012c100, GM_PMU_EPHY);
	clrsetbits_le32(GM_PMU_CLK_DIV1, 0xfc000000, (mhz / 25 - 1) << 26);
	clrsetbits_le32(GM_PMU_PINMUX3, 0xf0000000, 0x50000000);
	mdelay(10);
	writel(0x0012c101, GM_PMU_EPHY);	/* autonegotiate */

	return ftmac110_initialize(bis);
}
#endif
