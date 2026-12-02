# BLDC Drive

A 3-phase Brushless DC (BLDC) motor driver PCB designed in KiCad, intended for **12V** operation and **10–25A** continuous phase current, depending on thermal management and operating conditions.

---

## Board Preview

![BLDC Drive Top View](images/BLDC_DRIVE_TOP.png)

---

## Features

- **Input Voltage:** 12V
- **Output Current:** 10–25A (design target, depending on thermal management)
- **Gate Driver:** IR2110 half-bridge drivers (×3 — one per phase)
- **Power MOSFETs:** IRFZ44VZPBF N-channel MOSFETs in a 3-phase full-bridge configuration (6× total)
- **Current Sensing:** INA180A3 current-sense amplifiers
- **Bulk Decoupling:** 470µF electrolytic capacitors
- **EMI Filtering:** WE-CBF 0805 ferrite beads and 100nF bypass capacitors
- **Board Size:** 80mm × 80mm, 2-layer PCB
- **Connectors:** JST XH series
- **Designed with:** KiCad 8.0

---

## Schematic

![Schematic](images/Schematic.png)

---

## Bill of Materials (BOM)

| Designator | Component | Value / Part Number | Description |
|---|---|---|---|
| Q1–Q6 | N-Channel MOSFET | IRFZ44VZPBF | Power switch, TO-220 |
| U1–U3 | Gate Driver | IR2110 | Half-bridge gate driver |
| U4–U6 | Current Sense Amp | INA180A3 | 100V/V gain, SOT-23-5 |
| C_bulk | Electrolytic Cap | 470µF | Bulk supply decoupling |
| C_bypass | Ceramic Cap | 100nF | High-frequency bypass |
| C_gate | Ceramic Cap | 1µF / 10µF | Gate-drive bootstrap / filtering |
| R_sense | Shunt Resistor | 5mΩ 3W | Phase current sensing |
| R_gate | Resistor | 5Ω / 10Ω / 20Ω | Gate resistance |
| FB1–FBx | Ferrite Bead | WE-CBF 0805, 600Ω@100MHz | EMI filtering |
| J_motor | JST B9B-XH-A | 9-pin | Motor phase and Hall sensor connector |
| J_signal | JST B2B-XH-A | 2-pin | Signal/control connector |
| — | Screw Terminals | 2-pin, 3-pin | Power input/output terminals |

**Full interactive BOM:** `BLDC_Drive/bom/ibom.html`

---

## Firmware Implementation

The BLDC drive has been tested with an **Arduino UNO (ATmega328P)** implementing a sensorless six-step commutation algorithm.

The firmware handles motor startup, rotor-position detection through back-EMF sensing, phase commutation, PWM speed control, and encoder-based RPM measurement.

### 1. Motor Commutation

The motor is controlled using a six-step trapezoidal commutation sequence.

Each commutation step activates:
- One high-side MOSFET using PWM.
- One low-side MOSFET continuously.
- One floating phase for back-EMF sensing.

The six-step sequence is:

| Step | High-side switch | Low-side switch | Floating phase |
|---|---|---|---|
| 1 | A | B | C |
| 2 | A | C | B |
| 3 | B | C | A |
| 4 | B | A | C |
| 5 | C | A | B |
| 6 | C | B | A |

The firmware currently implements this sequence successfully, with motor commutation functioning as expected during testing.

### 2. Sensorless Back-EMF Detection

Rotor position is estimated using the back-EMF generated in the floating motor phase.

The implementation uses the ATmega328P internal analog comparator to detect zero crossings by comparing the floating phase voltage against a virtual neutral reference.

- Phase A back-EMF is monitored through AIN1 (D7).
- Phase B back-EMF is monitored through the ADC multiplexer (A2).
- Phase C back-EMF is monitored through the ADC multiplexer (A3).
- Comparator rising and falling edges determine the next commutation event.

The comparator interrupt triggers the next commutation step after detecting the expected zero crossing.

### 3. Open-Loop Startup

Since back-EMF is insufficient for reliable rotor-position detection at standstill, the firmware initially operates in open-loop mode.

The startup sequence:
1. Applies an initial PWM duty cycle.
2. Advances through the six commutation steps using timed intervals.
3. Gradually reduces the commutation interval to accelerate the motor.
4. Enables back-EMF detection and transfers control to sensorless commutation.

The current implementation uses a startup duty of 60/255 and an initial commutation interval of 5000µs, progressively reduced to 100µs.

### 4. PWM Generation

Hardware PWM is generated using the Arduino UNO's Timer1 and Timer2 peripherals.

| Arduino Pin | Timer Output | Function |
|---|---|---|
| D9 | OC1A | Phase C high-side PWM |
| D10 | OC1B | Phase B high-side PWM |
| D11 | OC2A | Phase A high-side PWM |
| D3 | GPIO | Phase C low-side control |
| D4 | GPIO | Phase B low-side control |
| D5 | GPIO | Phase A low-side control |

The PWM frequency is approximately 31.4kHz using phase-correct 8-bit PWM with no prescaling.

Only the selected high-side PWM output is enabled during each commutation step.

### 5. Encoder Feedback and RPM Measurement

A quadrature incremental encoder is used to measure motor speed.

Current implementation:
- Encoder resolution: 600 PPR.
- Quadrature decoding: 4× counting.
- Total resolution: 2400 counts per revolution.
- Encoder channel A: Arduino D2 (INT0).
- Encoder channel B: Arduino D8 (PCINT0).
- RPM reporting interval: 200ms.

Both encoder channels are monitored through hardware interrupts, and a quadrature transition table is used to determine the count direction.

**Current development status:** Motor commutation is functioning correctly, but the encoder-based RPM calculation and reporting still require revision and further validation. The reported RPM values should therefore be considered experimental rather than accurate measurements.

### 6. Serial Speed Control

Motor PWM duty can be adjusted through serial communication at 115200 baud.

| Command | Function |
|---|---|
| W / + / Up Arrow | Increase PWM duty |
| S / - / Down Arrow | Decrease PWM duty |

The duty cycle is adjusted in increments of 2, with configurable minimum and maximum limits.

### Firmware Development Status

| Functionality | Status |
|---|---|
| Open-loop motor startup | Implemented |
| Six-step commutation | Working |
| Sensorless BEMF detection | Working in current tests |
| Hardware PWM generation | Implemented |
| Serial speed control | Implemented |
| Quadrature encoder decoding | Implemented |
| RPM calculation and reporting | Requires revision |
| Hardware dead-time verification | Pending |
| Current feedback integration | Not yet implemented |

---

## Repository Structure

```text
BLDC_Drive/
├── BLDC_Drive/
│   ├── BLDC_Drive.kicad_sch
│   ├── BLDC_Drive.kicad_pcb
│   ├── BLDC_Drive.kicad_pro
│   ├── bom/
│   │   └── ibom.html
│   ├── Drill Files/
│   ├── gerber_to_order/
│   │   ├── BLDC_Drive_80.0x80.0mm_for_JLCPCB/
│   │   ├── BLDC_Drive_80.0x80.0mm_for_Elecrow/
│   │   ├── BLDC_Drive_80.0x80.0mm_for_PCBWay/
│   │   └── BLDC_Drive_80.0x80mm_for_FusionPCB/
│   └── plots/
│       └── BLDC_Drive__Assembly.pdf
├── AOD4184A/
├── IRFZ44VZPBF/
├── LIB_DRV8353SRTAR/
├── B2B-XH-A/
├── B9B-XH-A/
├── LM358P/
├── WE-CBF_0805/
└── cap_calculator.jsx
```

---

## PCB Layout

![PCB Top Layer](images/PCB_Top.png)

![PCB Bottom Layer](images/PCB_Bottom.png)

---

## Getting Started

### Requirements

- [KiCad 8.0](https://www.kicad.org/) or later.
- Arduino IDE.
- Arduino UNO (ATmega328P).
- 12V DC power supply with appropriate current limiting.
- Three-phase BLDC motor.
- Quadrature incremental encoder for RPM measurement.

### Opening the Project

1. Clone or download this repository.
2. Open KiCad and select **File → Open Project**.
3. Navigate to `BLDC_Drive/BLDC_Drive.kicad_pro`.
4. Import the custom component libraries from the component folders using their respective `how-to-import.htm` instructions.

### Ordering PCBs

Pre-generated Gerber files are available inside `BLDC_Drive/gerber_to_order/`.

| Manufacturer | Gerber Package |
|---|---|
| JLCPCB | `BLDC_Drive_80.0x80.0mm_for_JLCPCB.zip` |
| PCBWay | `BLDC_Drive_80.0x80.0mm_for_PCBWay.zip` |
| Elecrow | `BLDC_Drive_80.0x80.0mm_for_Elecrow.zip` |
| FusionPCB | `BLDC_Drive_80.0x80.0mm_for_FusionPCB.zip` |

Recommended PCB specifications: **2 layers, 2oz copper, HASL or ENIG finish.**

---

## Electrical Specifications

| Parameter | Value |
|---|---|
| Supply Voltage (V_bus) | 12V |
| Continuous Phase Current | 10–25A (design target) |
| MOSFET V_DS rating | 60V (IRFZ44VZPBF) |
| MOSFET I_D rating | 55A (IRFZ44VZPBF) |
| Gate Driver | IR2110 |
| Current Sense Gain | 100 V/V (INA180A3) |
| Shunt Resistance | 5mΩ |

---

## Warnings & Safety Notes

- Use appropriate heatsinking for all six power MOSFETs.
- Do not exceed 12V on the V_bus input without verifying all component voltage ratings.
- Verify bootstrap capacitor sizing using the included `cap_calculator.jsx` tool.
- The current hardware design does not include dedicated hardware overcurrent shutdown protection. Use appropriate current limiting and external protection.
- Verify gate-driver operation, gate-source voltage, switching transitions, and dead time before operating the power stage under load.
- The firmware's successful commutation does not establish that the power stage is protected against shoot-through or overcurrent.
- Do not operate the inverter if MOSFETs or gate-driver components show signs of damage.
- This board is designed for three-phase brushless DC motors.

---

## Assembly Notes

![Assembled Board](images/BLDC_Control_System.jpeg)

- Begin soldering with the smallest SMD components first (ferrite beads, bypass capacitors, and SOT-23 ICs).
- Solder power MOSFETs and screw terminals last.
- Refer to the interactive BOM (`bom/ibom.html`) for component placement.
- Use the assembly drawing PDF (`plots/BLDC_Drive__Assembly.pdf`) as a reference.

---

## Author

**Nabil Hassan**

Revision date: 2026-12-03

---

## Contributing

Pull requests and issue reports are welcome. If you find a bug in the schematic, PCB layout, or firmware, open an issue with a description and the relevant component reference or code section.
