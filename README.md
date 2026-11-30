# LilyPad Fall Alert Prototype

A LilyPad wearable prototype that combines motion and orientation data from an MPU6050 with a recovery window before requesting an SMS alert.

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
