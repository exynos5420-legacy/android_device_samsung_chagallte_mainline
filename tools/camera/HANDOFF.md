# Front camera (S5K6B2) handoff — 2026-12-05

## Working
- Kernel (android_kernel_mainline_exynos5 patches): DT `camera@13c00000` (samsung,fimc)
  with FIMC-Lite B (`fimc-lite1` alias) + CSIS1 (port@4, 4 lanes, settle 16, `mipi_phy 2`),
  sensor on i2c-gpio GPF0(4/5) (max drive), MCLK `CLK_SCLK_ISP_SENSOR2` on GPH0(7) 24 MHz,
  AVDD fixed reg GPY7(0), DVDD LDO20, reset GPE0(4), VT_CAM_ID GPY7(2) low.
- Sensor binds to the generic **CCS/SMIA** driver (`nokia,smia`): ident 09/6b20/100.
  Patch: no PHY_CTRL_CAPABILITY -> keep sensor default (was probe failure).
- media-dev patches: no FIMC-IS link when absent; FIMC-Lite used as runtime-PM `pmf`.
- GSC power domain: `aclk333_432_gscl` (GATE_BUS_TOP bit 7) must stay on (now CLK_IS_CRITICAL)
  and all GSCL gates on during PD transitions; before that PD STATUS stuck at 0x...6.
- Graph: smiapp pixel_array -> smiapp binner -> s5p-mipi-csis.1 -> FIMC-LITE.1 -> /dev/video6.
  Links csis->flite and flite(pad1)->video must be enabled (camcap does it).
- RAW8 GRBG 1936x1096 negotiates end to end; STREAMON ok.

## Not working yet: no frames
- CCS starts normal SMIA streaming (0x0100=1, PLL 24/6*160 = 640 Mbps, op_pix 80 MHz,
  link-frequencies list in DT, only 8 bpp valid with 4 lanes in its PLL model).
  Plain SMIA stream: CSIS INTSRC stays 0 (sensor not driving lanes).
- 0x0114 (CSI lane mode) reads 0 and ignores writes -> lane config is manufacturer-specific.
- **Vision mode works on MIPI**: `vision.sh` (downstream 6b2_vision.c init + 0x4100=1)
  gives thousands of CSIS IRQs + FIMC-Lite IRQs => lanes/D-PHY/CSIS/FLITE hardware OK.
- Normal mode + vision MIPI regs (`mipi.sh 0x7351:0x02 0x7352:0x48 0x7353:0x00 0x7354:0x00 0x7339:0x03`):
  CSIS now receives data but only ECC/CRC errors (set /sys/module/s5p_csis/parameters/debug=2).
- Next: sweep CSIS lane count (CONFIG[1:0], DPHYCTRL[4:0]) and HS settle (DPHYCTRL[31:27])
  live while streaming; find the S5K6B2 manufacturer MIPI/lane regs for normal mode (A5 fw
  `fimc_is_fw2_IMX134.bin` contains the module 9 init; UEFI CameraTest drove it with setfile_6b2).
  Then a CCS quirk/static-data (`ccs/smia-module-09-6b20-100.fw`) or a dedicated s5k6b2 driver,
  AE via 0x0202/0x0204, and an AIDL camera provider (raw Bayer -> software debayer).

## Tools (freestanding ARM, see header comments; push to /data/local/tmp)
- camload.sh: modprobe the camera stack. camcap.c: links + formats + stream + dump frame.
- memrd/memwr: /dev/mem register access. vision.sh / mipi.sh: sensor I2C experiments (bus 13).
- Never rmmod the camera modules while a capture is stuck (hung the tablet once).
