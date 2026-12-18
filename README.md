# LilyPad Fall Alert Prototype

A LilyPad wearable prototype that combines motion and orientation data from an MPU6050 with a recovery window before requesting an SMS alert.

**Full build guide:** wiring, parts list, firmware notes and bench photos are in the [complete LilyPad Fall Alert Prototype guide on SMB Robotics](https://smbrobotic.com/robotics-build-guides/lilypad-fall-alert-prototype/).

**Stage** · Firmware prototype

## System overview

```mermaid
flowchart TD
    n0["MPU6050 motion and orientation"] --> n1["LilyPad event-state logic"]
    n1["LilyPad event-state logic"] --> n2["Recovery window"]
    n2["Recovery window"] --> n3["GSM SMS request"]
```

## Project notes

- The experimental logic looks for a sequence of motion events and a change in orientation.
- The firmware checks the sensor and records a startup baseline. An attached GSM module handles the SMS request.

## Components

| Component | Use | Verified model or detail |
| --- | --- | --- |
| LilyPad Arduino Simple | Wearable controller | ATmega328 at 8 MHz in source header |
| MPU6050 | Motion and orientation sensing | Six-axis sensor on I2C at 0x68 |
| SIM900A | Original SMS transport | Model listed in project notes |
| Status LED | Local output | Firmware maps LED to digital 13 |

## Pin assignments

| Board | Signal | Pin | Notes |
| --- | --- | --- | --- |
| LilyPad Arduino Simple (ATmega328) | GSM software serial RX | Digital 2 | LilyPad receives data from the modem |
| LilyPad Arduino Simple (ATmega328) | GSM software serial TX | Digital 3 | LilyPad sends data to the modem |
| LilyPad Arduino Simple (ATmega328) | Status LED | Digital 13 | Output |
| LilyPad Arduino Simple (ATmega328) | MPU6050 I2C bus | Board default | Address 0x68. Sketch calls Wire.begin() without explicit pin numbers. |

## Setup and verification

1. Use a controlled bench motion test or recorded motion data. Do not ask a person to fall for a test.
2. Observe the event states with normal motion, a staged motion sequence, and a staged recovery.
3. Verify the alert state with a mock or isolated notification target instead of a personal or emergency phone number.

## Configuration notes

- The flow is experimental and has no documented clinical validation.
- The original firmware is held back because it contains a personal contact value.

## Release notes

- The public snapshot retains local sensing and state logic. The private recipient is blank and outbound alerts are disabled until a separately reviewed test destination is configured.

## Source files

- [source/firmware/lily_calibration.cpp](source/firmware/lily_calibration.cpp)

## Built by SMB Robotics

This project was built and tested by [SMB Robotics](https://smbrobotic.com/), an engineering team in Pakistan. Browse more open builds in our [ESP32 project ideas we have actually built](https://smbrobotic.com/esp32-project-ideas/). Need a custom version? See our [custom robotics services](https://smbrobotic.com/custom-robotics-services/) and [custom PCB design services](https://smbrobotic.com/custom-pcb-design-services/).
