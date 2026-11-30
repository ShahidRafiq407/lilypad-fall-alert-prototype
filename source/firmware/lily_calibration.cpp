/*
 * =============================================
 *  FALL DETECTION SYSTEM - PRODUCTION v3.0
 *  LilyPad Arduino Simple (ATmega328, 8MHz)
 *  MPU6050 + SIM900A
 *  Placement: Right Chest Pocket
 * =============================================
 *
 *  5-PHASE ALGORITHM:
 *  1) Filter   - Normal activity ignore
 *  2) Trigger  - Free-fall + Impact
 *  3) Orient   - 3D tilt ≥30° from standing
 *  4) Wait     - 5s recovery window
 *  5) Alert    - SMS via SIM900A
 *
 *  SERIAL COMMANDS:
 *  T = Thresholds | S = Sensor values
 *  G = GSM status | R = Re-calibrate
 *  C = Calibration tool (position tests)
 * =============================================
 */

#include <SoftwareSerial.h>
#include <Wire.h>
#include <math.h>

// ===== PINS =====
SoftwareSerial gsmSerial(2, 3);
const int LED_PIN = 13;
const int MPU_ADDR = 0x68;

// ===== THRESHOLDS (calibrated from real data) =====
#define FREE_FALL_THRESHOLD 0.5     // g (walk min=0.851)
#define IMPACT_THRESHOLD 2.0        // g (walk max=1.345)
#define SEVERE_IMPACT 3.0           // g (standalone with gyro)
#define GYRO_SPIKE_THRESHOLD 80.0   // deg/s (bend max=22)
#define ANGLE_CHANGE_THRESHOLD 30.0 // degrees from standing
#define FREE_FALL_WINDOW 1000       // ms free-fall → impact gap
#define CONFIRM_WAIT_TIME 5000      // ms recovery window
#define COOLDOWN_TIME 120000        // ms = 2 min (SIM900A needs this)

// ===== SCALES =====
#define ACCEL_SCALE 4096.0
#define GYRO_SCALE 65.5

// ===== SENSOR DATA =====
int16_t rawAcX, rawAcY, rawAcZ;
int16_t rawGyX, rawGyY, rawGyZ;
float accelX, accelY, accelZ, accelMag;
float gyroX, gyroY, gyroZ, gyroMag;

// ===== CALIBRATION =====
float standAcX, standAcY, standAcZ, standMag;
float offsetGyX = 0, offsetGyY = 0, offsetGyZ = 0;

// ===== STATE MACHINE =====
enum State {
  STATE_IDLE,
  STATE_FREE_FALL,
  STATE_IMPACT,
  STATE_CONFIRMING,
  STATE_ALERTING,
  STATE_COOLDOWN
};
State currentState = STATE_IDLE;

unsigned long freeFallTime = 0;
unsigned long impactTime = 0;
unsigned long confirmStartTime = 0;
unsigned long cooldownStartTime = 0;
unsigned long lastStatusPrint = 0;
unsigned long lastLedToggle = 0;
bool ledState = false;
bool calibToolActive = false;
bool sensorOK = true;

constexpr char EMERGENCY_NUM[] = "";  // Add a lab test recipient in a private copy only.

// =============================================
//  SETUP
// =============================================
void setup() {
  Serial.begin(9600);
  gsmSerial.begin(9600);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);
  Wire.begin();

  // Wake MPU6050
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x6B);
  Wire.write(0);
  Wire.endTransmission(true);

  // Accel ±8g
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x1C);
  Wire.write(0x10);
  Wire.endTransmission(true);

  // Gyro ±500°/s
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x1B);
  Wire.write(0x08);
  Wire.endTransmission(true);

  // Low-pass filter
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x1A);
  Wire.write(0x03);
  Wire.endTransmission(true);

  delay(500);

  Serial.println(F(""));
  Serial.println(F("=== FALL DETECTION v3.0 ==="));
  Serial.println(F(">>> SEEDHA KHARE RAHO <<<"));
  delay(1500);

  calibrateStanding();
  initGSM();

  Serial.println(F(""));
  Serial.println(F("[SYSTEM ARMED] Monitoring..."));
  Serial.println(F("Commands: T/S/G/R/C"));
  Serial.println(F(""));
  digitalWrite(LED_PIN, LOW);
}

// =============================================
//  CALIBRATION
// =============================================
void calibrateStanding() {
  long sAcX = 0, sAcY = 0, sAcZ = 0, sGyX = 0, sGyY = 0, sGyZ = 0;
  const int N = 200;
  Serial.print(F("  Calibrating"));
  for (int i = 0; i < N; i++) {
    readRawMPU();
    sAcX += rawAcX;
    sAcY += rawAcY;
    sAcZ += rawAcZ;
    sGyX += rawGyX;
    sGyY += rawGyY;
    sGyZ += rawGyZ;
    delay(10);
    if (i % 40 == 0)
      Serial.print(F("."));
  }
  standAcX = (float)sAcX / N / ACCEL_SCALE;
  standAcY = (float)sAcY / N / ACCEL_SCALE;
  standAcZ = (float)sAcZ / N / ACCEL_SCALE;
  standMag =
      sqrt(standAcX * standAcX + standAcY * standAcY + standAcZ * standAcZ);
  offsetGyX = (float)sGyX / N;
  offsetGyY = (float)sGyY / N;
  offsetGyZ = (float)sGyZ / N;
  Serial.print(F(" OK! Baseline="));
  Serial.print(standMag, 3);
  Serial.println(F("g"));
}

// =============================================
//  GSM FUNCTIONS
// =============================================
void flushGSM() {
  delay(100);
  while (gsmSerial.available())
    gsmSerial.read();
  delay(100);
  while (gsmSerial.available())
    gsmSerial.read();
}

String readGSMResponse(unsigned long timeout) {
  String resp = "";
  unsigned long start = millis();
  while (millis() - start < timeout) {
    while (gsmSerial.available()) {
      resp += (char)gsmSerial.read();
    }
    // Return early jab complete response mil jaye
    if (resp.indexOf("OK") >= 0 || resp.indexOf("ERROR") >= 0 ||
        resp.indexOf(">") >= 0 || resp.indexOf("+CMGS:") >= 0) {
      delay(200); // thoda aur data aaye toh le lo
      while (gsmSerial.available())
        resp += (char)gsmSerial.read();
      break;
    }
    delay(10);
  }
  resp.trim();
  return resp;
}

bool sendATCommand(const char *cmd, const char *expected,
                   unsigned long timeout) {
  flushGSM();
  delay(100);
  gsmSerial.println(cmd);
  String resp = readGSMResponse(timeout);
  return (resp.indexOf(expected) >= 0);
}

void initGSM() {
  Serial.print(F("  GSM init..."));
  delay(1000);
  if (sendATCommand("AT", "OK", 2000)) {
    Serial.println(F(" OK"));
  } else {
    Serial.println(F(" NO RESPONSE"));
  }
  sendATCommand("AT+CMGF=1", "OK", 1000);
}

void checkGSMStatus() {
  String resp;
  Serial.println(F(""));
  Serial.println(F("  == GSM STATUS =="));

  // Module check
  Serial.print(F("  Module:   "));
  if (sendATCommand("AT", "OK", 2000)) {
    Serial.println(F("ACTIVE"));
  } else {
    Serial.println(F("NOT RESPONDING!"));
    return;
  }
  delay(500);

  // SIM check
  flushGSM();
  gsmSerial.println("AT+CPIN?");
  resp = readGSMResponse(3000);
  Serial.print(F("  SIM:      "));
  if (resp.indexOf("READY") >= 0)
    Serial.println(F("READY"));
  else if (resp.indexOf("SIM PIN") >= 0)
    Serial.println(F("NEEDS PIN"));
  else
    Serial.println(F("NOT DETECTED"));
  delay(500);

  // Signal
  flushGSM();
  gsmSerial.println("AT+CSQ");
  resp = readGSMResponse(3000);
  Serial.print(F("  Signal:   "));
  int idx = resp.indexOf("+CSQ: ");
  if (idx >= 0) {
    int comma = resp.indexOf(',', idx);
    int csq = resp.substring(idx + 6, comma).toInt();
    Serial.print(csq);
    Serial.print(F("/31 "));
    if (csq == 0)
      Serial.println(F("NONE"));
    else if (csq <= 9)
      Serial.println(F("WEAK"));
    else if (csq <= 19)
      Serial.println(F("GOOD"));
    else
      Serial.println(F("EXCELLENT"));
  } else
    Serial.println(F("?"));
  delay(500);

  // Network
  flushGSM();
  gsmSerial.println("AT+CREG?");
  resp = readGSMResponse(3000);
  Serial.print(F("  Network:  "));
  if (resp.indexOf(",1") >= 0)
    Serial.println(F("REGISTERED"));
  else if (resp.indexOf(",5") >= 0)
    Serial.println(F("ROAMING"));
  else if (resp.indexOf(",2") >= 0)
    Serial.println(F("SEARCHING..."));
  else
    Serial.println(F("NOT REGISTERED"));
  delay(500);

  // Operator
  flushGSM();
  gsmSerial.println("AT+COPS?");
  resp = readGSMResponse(3000);
  Serial.print(F("  Operator: "));
  int q1 = resp.indexOf('"');
  int q2 = resp.indexOf('"', q1 + 1);
  if (q1 >= 0 && q2 > q1)
    Serial.println(resp.substring(q1 + 1, q2));
  else
    Serial.println(F("---"));

  Serial.println(F(""));
}

bool sendEmergencySMS() {
  if (EMERGENCY_NUM[0] == '\0') {
    Serial.println(F("Bench demo: no SMS test recipient configured."));
    return false;
  }
  Serial.println(F("  GSM: Preparing SMS..."));

  // Hard flush - clear everything
  flushGSM();
  delay(1000);
  flushGSM();

  // Check module alive
  if (!sendATCommand("AT", "OK", 3000)) {
    Serial.println(F("  ERROR: GSM not responding!"));
    return false;
  }
  delay(500);

  // Set text mode
  if (!sendATCommand("AT+CMGF=1", "OK", 2000)) {
    Serial.println(F("  ERROR: CMGF failed!"));
    return false;
  }
  delay(500);

  // Send number
  flushGSM();
  gsmSerial.print("AT+CMGS=\"");
  gsmSerial.print(EMERGENCY_NUM);
  gsmSerial.println("\"");

  // Wait for '>' prompt
  String prompt = readGSMResponse(5000);
  if (prompt.indexOf(">") < 0) {
    Serial.println(F("  ERROR: No SMS prompt!"));
    gsmSerial.write(27); // ESC cancel
    delay(2000);
    flushGSM();
    return false;
  }

  // Write message
  gsmSerial.print("EMERGENCY! Fall detected. Person may need help.");
  delay(100);

  // Send with CTRL+Z
  gsmSerial.write(26);

  // Wait for network confirmation
  Serial.println(F("  Waiting for confirm..."));
  String resp = readGSMResponse(20000);

  bool success = (resp.indexOf("+CMGS:") >= 0);

  // CRITICAL: Hard cleanup after SMS - yahi fix hai
  delay(3000);                     // Module ko settle hone do
  flushGSM();                      // Buffer saaf
  sendATCommand("AT", "OK", 2000); // Module reset to command mode
  delay(500);
  flushGSM(); // Phir se saaf

  if (success) {
    Serial.println(F("  SMS CONFIRMED!"));
    return true;
  } else {
    Serial.print(F("  SMS FAILED. Resp: "));
    Serial.println(resp);
    return false;
  }
}

// =============================================
//  MAIN LOOP
// =============================================
void loop() {
  // If calibration tool is active
  if (calibToolActive) {
    handleCalibTool();
    return;
  }

  // Serial commands pehle handle karo (taki sensor error mein bhi G ya T kaam
  // kare)
  handleSerialCommands();

  readAndProcess();
  if (!sensorOK)
    return; // Sensor wire loose - skip state machine

  unsigned long now = millis();

  switch (currentState) {
  case STATE_IDLE:
    handleIdle(now);
    updateLED(now, 0);
    break;
  case STATE_FREE_FALL:
    handleFreeFall(now);
    updateLED(now, 100);
    break;
  case STATE_IMPACT:
    handleImpact(now);
    updateLED(now, 100);
    break;
  case STATE_CONFIRMING:
    handleConfirming(now);
    updateLED(now, 300);
    break;
  case STATE_ALERTING:
    handleAlerting();
    digitalWrite(LED_PIN, HIGH);
    break;
  case STATE_COOLDOWN:
    handleCooldown(now);
    updateLED(now, 1000);
    break;
  }
  delay(5);
}

// =============================================
//  PHASE 1 & 2: IDLE
// =============================================
void handleIdle(unsigned long now) {
  if (accelMag < FREE_FALL_THRESHOLD) {
    currentState = STATE_FREE_FALL;
    freeFallTime = now;
    Serial.print(F("[P2] FREE-FALL! "));
    Serial.print(accelMag, 3);
    Serial.println(F("g"));
    return;
  }
  if (accelMag > SEVERE_IMPACT && gyroMag > GYRO_SPIKE_THRESHOLD) {
    currentState = STATE_IMPACT;
    impactTime = now;
    Serial.print(F("[P2] SEVERE IMPACT! "));
    Serial.print(accelMag, 3);
    Serial.print(F("g Gyro="));
    Serial.print(gyroMag, 1);
    Serial.println(F("d/s"));
  }
}

// =============================================
//  PHASE 2b: WAITING FOR IMPACT
// =============================================
void handleFreeFall(unsigned long now) {
  if (now - freeFallTime > FREE_FALL_WINDOW) {
    Serial.println(F("[P2] No impact. Reset."));
    currentState = STATE_IDLE;
    return;
  }
  if (accelMag > IMPACT_THRESHOLD) {
    currentState = STATE_IMPACT;
    impactTime = now;
    Serial.print(F("[P2] IMPACT! "));
    Serial.print(accelMag, 3);
    Serial.print(F("g ("));
    Serial.print(now - freeFallTime);
    Serial.println(F("ms)"));
  }
}

// =============================================
//  PHASE 3: ORIENTATION CHECK
// =============================================
void handleImpact(unsigned long now) {
  if (now - impactTime < 300)
    return;

  float angle = calculate3DAngle();
  Serial.print(F("[P3] Tilt="));
  Serial.print(angle, 1);
  Serial.println(F("°"));

  if (angle >= ANGLE_CHANGE_THRESHOLD) {
    currentState = STATE_CONFIRMING;
    confirmStartTime = now;
    Serial.println(F("[P4] POSSIBLE FALL! 5s recovery window..."));
  } else {
    Serial.println(F("[P3] Not a fall. Reset."));
    currentState = STATE_IDLE;
  }
}

// =============================================
//  PHASE 4: RECOVERY WAIT
// =============================================
void handleConfirming(unsigned long now) {
  float angle = calculate3DAngle();
  float recoveryThresh = ANGLE_CHANGE_THRESHOLD * 0.6;

  if (angle < recoveryThresh) {
    Serial.println(F("[P4] RECOVERED! Alert cancelled."));
    currentState = STATE_IDLE;
    return;
  }

  if (now - lastStatusPrint >= 1000) {
    unsigned long rem = (CONFIRM_WAIT_TIME - (now - confirmStartTime)) / 1000;
    Serial.print(F("[P4] "));
    Serial.print(rem);
    Serial.print(F("s left, tilt="));
    Serial.print(angle, 1);
    Serial.println(F("°"));
    lastStatusPrint = now;
  }

  if (now - confirmStartTime >= CONFIRM_WAIT_TIME) {
    Serial.println(F("[P4] NO RECOVERY!"));
    currentState = STATE_ALERTING;
  }
}

// =============================================
//  PHASE 5: ALERT
// =============================================
void handleAlerting() {
  Serial.println(F(""));
  Serial.println(F("*** FALL CONFIRMED! Sending SMS... ***"));

  bool success = sendEmergencySMS();

  if (success) {
    Serial.println(F("*** SMS sent successfully! ***"));
  } else {
    Serial.println(F("*** SMS sending failed! ***"));
  }

  currentState = STATE_COOLDOWN;
  cooldownStartTime = millis();
  Serial.print(F("Cooldown: "));
  Serial.print(COOLDOWN_TIME / 1000);
  Serial.println(F("s"));
  Serial.println(F(""));
}

// =============================================
//  COOLDOWN
// =============================================
void handleCooldown(unsigned long now) {
  if (now - cooldownStartTime >= COOLDOWN_TIME) {
    Serial.println(F("[OK] Cooldown done. System re-armed."));
    currentState = STATE_IDLE;
    digitalWrite(LED_PIN, LOW);
  }
}

// =============================================
//  3D ANGLE FROM STANDING
// =============================================
float calculate3DAngle() {
  float dot = accelX * standAcX + accelY * standAcY + accelZ * standAcZ;
  if (accelMag < 0.01 || standMag < 0.01)
    return 0.0;
  float cosA = dot / (accelMag * standMag);
  if (cosA > 1.0)
    cosA = 1.0;
  if (cosA < -1.0)
    cosA = -1.0;
  return acos(cosA) * 180.0 / M_PI;
}

// =============================================
//  SENSOR FUNCTIONS
// =============================================
void readRawMPU() {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x3B);
  Wire.endTransmission(false);
  int bytesReceived = Wire.requestFrom(MPU_ADDR, 14, true);
  if (bytesReceived != 14) {
    // I2C failed - wire loose ya sensor disconnect
    sensorOK = false;
    rawAcX = rawAcY = rawAcZ = 0;
    rawGyX = rawGyY = rawGyZ = 0;
    return;
  }
  sensorOK = true;
  rawAcX = Wire.read() << 8 | Wire.read();
  rawAcY = Wire.read() << 8 | Wire.read();
  rawAcZ = Wire.read() << 8 | Wire.read();
  Wire.read() << 8 | Wire.read(); // skip temp
  rawGyX = Wire.read() << 8 | Wire.read();
  rawGyY = Wire.read() << 8 | Wire.read();
  rawGyZ = Wire.read() << 8 | Wire.read();
}

void readAndProcess() {
  readRawMPU();
  accelX = (float)rawAcX / ACCEL_SCALE;
  accelY = (float)rawAcY / ACCEL_SCALE;
  accelZ = (float)rawAcZ / ACCEL_SCALE;
  accelMag = sqrt(accelX * accelX + accelY * accelY + accelZ * accelZ);
  gyroX = ((float)rawGyX - offsetGyX) / GYRO_SCALE;
  gyroY = ((float)rawGyY - offsetGyY) / GYRO_SCALE;
  gyroZ = ((float)rawGyZ - offsetGyZ) / GYRO_SCALE;
  gyroMag = sqrt(gyroX * gyroX + gyroY * gyroY + gyroZ * gyroZ);
}

// =============================================
//  LED
// =============================================
void updateLED(unsigned long now, int interval) {
  if (interval == 0) {
    digitalWrite(LED_PIN, LOW);
    return;
  }
  if (now - lastLedToggle >= (unsigned long)interval) {
    ledState = !ledState;
    digitalWrite(LED_PIN, ledState);
    lastLedToggle = now;
  }
}

// =============================================
//  SERIAL COMMANDS
// =============================================
void handleSerialCommands() {
  if (!Serial.available())
    return;

  char cmd = Serial.read();

  // Ignore newlines and spaces (instead of blocking flush)
  if (cmd == '\n' || cmd == '\r' || cmd == ' ') {
    return;
  }

  switch (cmd) {
  case 'T':
  case 't':
    Serial.println(F(""));
    Serial.println(F("  -- Thresholds --"));
    Serial.print(F("  FreeFall: <"));
    Serial.print(FREE_FALL_THRESHOLD, 1);
    Serial.println(F("g"));
    Serial.print(F("  Impact:   >"));
    Serial.print(IMPACT_THRESHOLD, 1);
    Serial.println(F("g"));
    Serial.print(F("  Severe:   >"));
    Serial.print(SEVERE_IMPACT, 1);
    Serial.println(F("g"));
    Serial.print(F("  Gyro:     >"));
    Serial.print(GYRO_SPIKE_THRESHOLD, 0);
    Serial.println(F("d/s"));
    Serial.print(F("  Angle:    >"));
    Serial.print(ANGLE_CHANGE_THRESHOLD, 0);
    Serial.println(F("deg"));
    Serial.print(F("  Wait:     "));
    Serial.print(CONFIRM_WAIT_TIME / 1000);
    Serial.println(F("s"));
    Serial.print(F("  Cooldown: "));
    Serial.print(COOLDOWN_TIME / 1000);
    Serial.println(F("s"));
    Serial.println(F(""));
    break;

  case 'S':
  case 's': {
    float a = calculate3DAngle();
    Serial.println(F(""));
    Serial.print(F("  |Accel|="));
    Serial.print(accelMag, 3);
    Serial.println(F("g"));
    Serial.print(F("  |Gyro|="));
    Serial.print(gyroMag, 1);
    Serial.println(F("d/s"));
    Serial.print(F("  Tilt="));
    Serial.print(a, 1);
    Serial.println(F("deg"));
    Serial.print(F("  State: "));
    switch (currentState) {
    case STATE_IDLE:
      Serial.println(F("IDLE"));
      break;
    case STATE_FREE_FALL:
      Serial.println(F("FREE-FALL"));
      break;
    case STATE_IMPACT:
      Serial.println(F("IMPACT"));
      break;
    case STATE_CONFIRMING:
      Serial.println(F("CONFIRMING"));
      break;
    case STATE_ALERTING:
      Serial.println(F("ALERTING"));
      break;
    case STATE_COOLDOWN:
      Serial.println(F("COOLDOWN"));
      break;
    }
    Serial.println(F(""));
    break;
  }

  case 'R':
  case 'r':
    Serial.println(F("  Re-calibrating... KHARE RAHO"));
    calibrateStanding();
    break;

  case 'G':
  case 'g':
    checkGSMStatus();
    break;

  case 'C':
  case 'c':
    calibToolActive = true;
    printCalibMenu();
    break;
  }
}

// =============================================
//  CALIBRATION TOOL (press C to enter)
// =============================================
float angleX, angleY;

void updateAngles() {
  readAndProcess();
  angleX = atan2(accelY, accelZ) * 180.0 / M_PI;
  angleY = atan2(accelX, accelZ) * 180.0 / M_PI;
}

void printCalibMenu() {
  Serial.println(F(""));
  Serial.println(F("== CALIBRATION TOOL =="));
  Serial.println(F("  1=Standing 2=Bending 3=Sitting"));
  Serial.println(F("  4=Walking  5=Lying   6=Fall"));
  Serial.println(F("  7=Live     0=Exit"));
  Serial.println(F(""));
}

void handleCalibTool() {
  // Live mode
  static bool liveMode = false;

  if (liveMode) {
    updateAngles();
    Serial.print(accelMag, 3);
    Serial.print(F("g "));
    Serial.print(angleX, 1);
    Serial.print(F("° "));
    Serial.print(angleY, 1);
    Serial.print(F("° "));
    Serial.print(gyroMag, 1);
    Serial.println(F("d/s"));
    delay(200);

    if (Serial.available()) {
      char c = Serial.read();
      while (Serial.available())
        Serial.read();
      if (c == '0') {
        liveMode = false;
        printCalibMenu();
      }
    }
    return;
  }

  if (!Serial.available())
    return;
  char input = Serial.read();
  while (Serial.available())
    Serial.read();

  if (input == '0') {
    calibToolActive = false;
    Serial.println(F("[Exit] Back to monitoring."));
    return;
  }
  if (input == '7') {
    liveMode = true;
    Serial.println(F("[LIVE] Type 0 to stop"));
    return;
  }

  const char *names[] = {"",        "STANDING", "BENDING",
                         "SITTING", "WALKING",  "LYING"};
  if (input >= '1' && input <= '5') {
    int idx = input - '0';
    Serial.print(F("  Recording: "));
    Serial.println(names[idx]);
    Serial.println(F("  3..."));
    delay(1000);
    Serial.println(F("  2..."));
    delay(1000);
    Serial.println(F("  1..."));
    delay(1000);
    Serial.println(F("  GO!"));

    float sMag = 0, sAnX = 0, sAnY = 0, sGy = 0;
    float minM = 99, maxM = 0;
    const int N = 50;

    for (int i = 0; i < N; i++) {
      updateAngles();
      float gm = gyroMag;
      sMag += accelMag;
      sAnX += angleX;
      sAnY += angleY;
      sGy += gm;
      if (accelMag < minM)
        minM = accelMag;
      if (accelMag > maxM)
        maxM = accelMag;
      delay(20);
    }

    Serial.println(F("  -- RESULT --"));
    Serial.print(F("  Mag: "));
    Serial.print(sMag / N, 3);
    Serial.print(F("g ("));
    Serial.print(minM, 3);
    Serial.print(F("-"));
    Serial.print(maxM, 3);
    Serial.println(F(")"));
    Serial.print(F("  AngleX: "));
    Serial.print(sAnX / N, 1);
    Serial.println(F("°"));
    Serial.print(F("  AngleY: "));
    Serial.print(sAnY / N, 1);
    Serial.println(F("°"));
    Serial.print(F("  Gyro: "));
    Serial.print(sGy / N, 1);
    Serial.println(F("d/s"));
    Serial.println(F(""));
  } else if (input == '6') {
    Serial.println(F("  FALL SIM: Device girao 3 sec mein"));
    Serial.println(F("  ENTER dabao jab ready"));
    while (!Serial.available())
      delay(50);
    while (Serial.available())
      Serial.read();
    Serial.println(F("  3..."));
    delay(1000);
    Serial.println(F("  2..."));
    delay(1000);
    Serial.println(F("  1... GIRAO!"));
    delay(500);

    float peak = 0, lowest = 99;
    for (int i = 0; i < 150; i++) {
      updateAngles();
      if (accelMag < lowest)
        lowest = accelMag;
      if (accelMag > peak)
        peak = accelMag;
      delay(20);
    }
    Serial.print(F("  Lowest(freefall): "));
    Serial.print(lowest, 3);
    Serial.println(F("g"));
    Serial.print(F("  Peak(impact): "));
    Serial.print(peak, 3);
    Serial.println(F("g"));
    Serial.println(F(""));
  }
}
