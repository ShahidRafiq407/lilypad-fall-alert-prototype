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
