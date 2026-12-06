# Acoustic drone detection system

One Digilent Arty Z7-20 (Zynq-7000) board with five MP34DT01-M PDM microphones mounted in
a pyramid geometry. Programmable Logic (PL) handles 2.78 MHz PDM clock generation, CIC
decimation, DC removal, 300 Hz autocorrelation detection and 9-tap TDOA cross-correlation.
Bare-metal ARM Cortex-A9 software on the Processing System (PS) polls the AXI4-Lite
registers on each new PL frame, computes azimuth and elevation angles using the hardware
FPU, and streams results over UART. Full 5-microphone assembly and bench calibration are
in progress.

## Hardware setup

- Board jumpers: `JP5` on `USB` (USB power), `JP4` on `JTAG` (boot/program from Vitis).
- Microphone power: `3.3 V` (`MP34DT01-M` operating range is `1.64–3.6 V`) with shared `GND`.
- Tie `L/R` (`SEL`) to `GND` on all microphones. `clock_divider.v` samples `pdm_data_in`
  `80 ns` after the rising edge of `pdm_clock`, which requires data to be driven while
  `CLK == 1`.
- Array geometry (`Maketas.stl`): square-base pyramid (`BOX_SIZE = 37 cm`,
  `BOX_HEIGHT = 25 cm`). `mic0` sits at the apex; `mic1..mic4` sit at the four base
  corners ordered clockwise starting from bottom-left.

Pin mapping defined in `constraints/arty_z7_20.xdc` (`LVCMOS33`):

| Channel | Pyramid position | `pdm_clock_0` pin | `pdm_data_in_0` pin |
| --- | --- | --- | --- |
| `mic0` | Apex (reference / detector) | `U5` (`ck_io26`) | `T14` (`ck_io0`) |
| `mic1` | Base bottom-left | `V5` (`ck_io27`) | `U12` (`ck_io1`) |
| `mic2` | Base top-left | `V6` (`ck_io28`) | `U13` (`ck_io2`) |
| `mic3` | Base top-right | `U7` (`ck_io29`) | `V13` (`ck_io3`) |
| `mic4` | Base bottom-right | `V7` (`ck_io30`) | `V15` (`ck_io4`) |

Bench status: AXI communication, `frame_counter` synchronization and live 2-microphone
acquisition (`mic0`, `mic1`) are verified on hardware; the detector separates a 300 Hz
sine test tone from background music and outputs live TDOA updates over UART.

## Signal processing pipeline

Zynq PS supplies `FCLK_CLK0` at `100 MHz` and active-low `S_AXI_ARESETN` through
`rst_ps7_0_100M` (inverted to active-high `reset` inside `axi_drone_detector.v`).
All five microphone chains share the same `pdm_read_flag`, keeping PCM samples aligned.

### PL execution order

| Module | Path | What it does |
| --- | --- | --- |
| Clock divider | `rtl_v2/clock_divider.v` | Divides `100 MHz` by `36` to drive `pdm_clock[4:0]` at `2.778 MHz` (50% duty cycle) and pulses `pdm_read_flag` `80 ns` after the rising edge. |
| CIC decimator (x5) | `rtl_v2/cic_decimator.v` | Maps PDM bits to `+1`/`-1`, runs 3 integrator stages and 3 comb stages at `R = 1024`, and outputs 24-bit signed audio (`[31:8]`) with `cic_ready_flag`. |
| DC removal (x5) | `rtl_v2/dc_removal.v` | Runs a multiplier-free 1st-order IIR high-pass filter (`~54 Hz` cutoff) to strip microphone DC bias and truncates to 16-bit signed PCM (`[23:8]`). |
| Autocorrelation detector | `rtl_v2/mic_correlation.v` | Buffers 9 PCM samples of `mic0`, accumulates zero-lag energy and 9-sample lag correlation over 256 samples (`~94.4 ms`), drives `drone_detected_flag`, and taps `memory0[4]` as the centered reference signal. |
| TDOA correlator (x4) | `rtl_v2/tdoa_correlator.v` | Buffers 9 PCM samples of `mic1..4`, cross-correlates against delayed `mic0` across 9 lags (`0..8`, center `4`) while `drone_detected_flag == 1`, finds the peak `best_id`, raises `best_id_flag`, and increments the 2-bit `frame_counter`. Clears `best_id_flag`, `counter` and accumulators when `drone_detected_flag == 0`. |
| AXI4-Lite wrapper | `rtl_v2/axi_drone_detector.v` | Instantiates `PL_Connector` and exposes `STATUS` (`0x00`) and `MAGIC` (`0x04`) registers to Zynq `M_AXI_GP0`. |

## DSP calculations and parameters

Values below match the current RTL implementation in `rtl_v2/`.

| Stage | Parameter / formula | Value | Source |
| --- | --- | --- | --- |
| PDM clock | `100 MHz / 36` (18 high, 18 low) | `2.778 MHz` (within `1.0–3.25 MHz` spec) | `rtl_v2/clock_divider.v` |
| Read strobe delay | `8 cycles * 10 ns` after rising `pdm_clock` | `80 ns` (`> 18 ns` mic `T_en`) | `rtl_v2/clock_divider.v` |
| Max Doppler freq | `900 Hz * (343 / (343 - 55.6))` at `200 km/h` | `1074 Hz` (3rd harmonic) | `rtl_v2/cic_decimator.v` |
| CIC decimation | `N = 3`, `R = 1024`, `M = 1`; `f_pdm / 1024` | `f_pcm = 2712.7 Hz`, `f_nyquist = 1356.3 Hz` | `rtl_v2/cic_decimator.v` |
| CIC bit growth | `N * log2(R * M) = 3 * 10` + 2-bit bipolar input | `32-bit` signed registers, output `[31:8]` (24-bit) | `rtl_v2/cic_decimator.v` |
| DC blocker cutoff | `y[n] = x[n] - x[n-1] + (1 - 2^-3) * y[n-1]`; `f_pcm / (2 * pi * 8)` | `-3 dB @ 54 Hz`, output `[23:8]` (16-bit PCM) | `rtl_v2/dc_removal.v` |
| Detector lag | `T_pcm = 368.6 us`; `300 Hz` period `3.33 ms / 368.6 us` | `9` samples (`accumulator_8 > (accumulator_0 >>> 1)`) | `rtl_v2/mic_correlation.v` |
| Detection window | `256 * 368.6 us` | `94.4 ms` per decision | `rtl_v2/mic_correlation.v` |
| TDOA accumulators | `256 * (-32768)^2 = 2^38 < 2^39 - 1` | `40-bit` signed (`DSP48E1` compatible) | `rtl_v2/tdoa_correlator.v` |
| TDOA idle budget | `(1 / 2712.7 Hz) / 10 ns` | `36,832` cycles between samples (search uses `9`) | `rtl_v2/tdoa_correlator.v` |
| Spatial step (`R=1024`) | `343 m/s * 368.6 us` | `~12.6 cm` path difference per `best_id` step | derived from `f_pcm` |

## Direction calculation (ARM PS)

Implemented in `Vitis_PS/drone_app/src/main.c` using the Cortex-A9 hardware FPU
(`-mfpu=vfpv3 -mfloat-abi=hard`, linked with `libm` via `USER_LINK_LIBRARIES = "m"` in
`Vitis_PS/drone_app/src/UserConfig.cmake`).

On startup, PS verifies `MAGIC == 0x1234ABCD`, then polls `STATUS` every `150 us`
(without interrupts) and runs angle calculation only when `frame_counter` changes
(`last_frame != frame_counter`):

1. Convert each 0..8 correlator peak to a signed lag relative to `CENTER_MEMORY = 4`:
   - `b_i = id_i - 4` (range `-4..+4`; positive when base `mic_i` receives sound before apex `mic0`).
2. Combine the four clockwise base corners into directional components:
   - `X = (b1 + b2) - (b3 + b4)` (left pair vs right pair)
   - `Y = (b2 + b3) - (b1 + b4)` (top pair vs bottom pair)
   - `Z = -(b1 + b2 + b3 + b4)` (overhead sound hits apex `mic0` first, giving `b1..b4 < 0` and positive `Z`)
3. Compute horizontal azimuth and vertical elevation angles in degrees:
   - `azimuth = atan2f(Y, X) * (180 / M_PI)`
   - `Z_norm = Z / BOX_HEIGHT` (`BOX_HEIGHT = 25.0 cm`)
   - `XY_norm = sqrtf(X*X + Y*Y) / (BOX_SIZE / 2.0)` (`BOX_SIZE = 37.0 cm`)
   - `vertical = atan2f(Z_norm, XY_norm) * (180 / M_PI)`

Because `X`, `Y` and `Z` each sum four lag differences, the common `4 * c / f_pcm` scale
factor cancels out inside both `atan2f` ratios.

## AXI4-Lite register map

Mapped at base address `0x40000000` (`0x1000` range on `ps7_m_axi_gp0`, decoded on `ARADDR[3:2]`).
Writes return `OKAY` (`2'b00`) and are currently ignored.

| Offset | Name | Access | Bits | Description |
| --- | --- | --- | --- | --- |
| `0x00` | `STATUS` | RO | `[3:0]` | `best_id1` (`mic1` vs `mic0`, `4` = zero lag) |
| `0x00` | `STATUS` | RO | `[7:4]` | `best_id2` (`mic2` vs `mic0`) |
| `0x00` | `STATUS` | RO | `[11:8]` | `best_id3` (`mic3` vs `mic0`) |
| `0x00` | `STATUS` | RO | `[15:12]` | `best_id4` (`mic4` vs `mic0`) |
| `0x00` | `STATUS` | RO | `[19:16]` | `best_id_flag4..1` (correlator done flags) |
| `0x00` | `STATUS` | RO | `[20]` | `drone_detected_flag` (`mic0` detector output) |
| `0x00` | `STATUS` | RO | `[22:21]` | `frame_counter` (2-bit counter incremented each completed TDOA window) |
| `0x00` | `STATUS` | RO | `[31:23]` | Reserved (`0`) |
| `0x04` | `MAGIC` | RO | `[31:0]` | Fixed `0x1234ABCD` bus sanity check |

## Running on hardware

Connect Arty Z7-20 over USB and locate the UART interface (on Digilent FT2232H,
`ttyUSB0` is typically JTAG and `ttyUSB1` is `uart0`):

```bash
ls /dev/ttyUSB*
picocom -b 115200 /dev/ttyUSB1
```

Open the serial terminal before launching the application in Vitis so the one-shot
`MAGIC` register printout is not missed.

Launch `drone_app_app_hw_1` from `Vitis_PS/` (`Vitis_PS/drone_app/_ide/launch.json`).
The launch configuration resets the system, programs `interconnect_wrapper.bit` into PL,
runs `ps7_init.tcl`, and loads `drone_app.elf` onto `ps7_cortexa9_0`.

Expected serial output (`115200 8N1`):

```text
Magic register (0x04): 0x1234ABCD
AXI-WORKS!
DRONE: 1 | AZIMUTH: 45 | VERTICAL: 32
```

## Simulation and Python verification

Python scripts generate 1st-order Delta-Sigma PDM bitstreams for Vivado behavioral
simulation and plot FFT verification results from testbench output files.

| Test scope | Generator script | Vivado testbench | Verification script |
| --- | --- | --- | --- |
| CIC decimator | `scripts/cic_scripts/generate_pdm.py` | `rtl_v2/TestBench/tb_cic_decimator.v` | `scripts/cic_scripts/check_cic.py` |
| CIC + DC blocker | `scripts/converter_scripts/pdm_to_pcm_test.py` | `rtl_v2/TestBench/tb_pdm_to_pcm.v` | `scripts/converter_scripts/check_pdm_to_pcm.py` |
| Full 5-mic PL path | `scripts/PL_Connector_scripts/PL_connector_test.py` | `rtl_v2/TestBench/tb_PL_Connector.v` | Vivado waveform (`Vivado PL Simulation.png`) |
| AXI4-Lite slave | — | `rtl_v2/TestBench/tb_axi_drone_detector.v` | Vivado Tcl console (`$display`) |

Run the generator and FFT check scripts from `scripts/DataFiles/` (or adjust their
relative paths to match where the testbenches read/write `.txt` files):

```bash
cd scripts/DataFiles
python3 ../cic_scripts/generate_pdm.py
# run tb_cic_decimator.v in Vivado
python3 ../cic_scripts/check_cic.py
```

## Components and versions

| Component | Version / part | Location / notes |
| --- | --- | --- |
| FPGA SoC | `xc7z020clg400-1` (Arty Z7-20) | PS `650 MHz`, PL `FCLK_CLK0 = 100 MHz` |
| MEMS microphones | ST `MP34DT01-M` (x5) | `3.3 V`, `L/R = GND`, PDM output |
| Vivado | `2026.1` | Block design in `IP_blocks/interconnect/interconnect.bd` |
| Vitis Unified IDE | `2026.1` | Platform `Vitis_PS/AcousticDetection/`, app `Vitis_PS/drone_app/` |
| Bare-metal firmware | C (`xil_io`, `xil_printf`, `libm`) | `Vitis_PS/drone_app/src/main.c` (`vfpv3` hard-float) |
| Simulation scripts | Python (`numpy`, `matplotlib`) | `scripts/` |

## Known limitations and TODO

- Solder and mount all 5 `MP34DT01-M` microphones onto `Maketas.stl` and verify 3D azimuth and elevation tracking across all quadrants.
- Replace PS `usleep(150)` polling with a PL-to-PS interrupt (`IRQ_F2P`).
- Add guard bits and saturation logic to `dc_removal.v` so loud acoustic transients cannot wrap around inside the IIR feedback loop.
- Re-evaluate CIC decimation ratio `R` (currently `1024`, ~12.6 cm per sample) and consider 3-point parabolic sub-sample interpolation on ARM for finer angular resolution.
- Time-multiplex TDOA multipliers and add a pipeline stage to reduce DSP usage (currently 38 `DSP48E1`) and improve 100 MHz timing margin (`WNS = 0.313 ns`).
- Extend acoustic signature detection beyond fixed 300 Hz harmonics (e.g., other UAV/acoustic targets).
