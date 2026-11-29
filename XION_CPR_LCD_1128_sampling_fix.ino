
#include <Arduino.h>
#include <Wire.h>
#include <SPI.h>

#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <Adafruit_ADS1X15.h>
#include <Adafruit_VL53L0X.h>
#include <MFRC522.h>
#include <DFRobotDFPlayerMini.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include "xion_logo_compact.h"

// Forward declaration: required by Arduino IDE auto-generated prototypes.
typedef struct StudentStats StudentStats;

// ================================================
// 1. PIN SETTINGS
// ================================================

// I2C
#define I2C_SDA 21
#define I2C_SCL 22

// LCD ST7789V
#define TFT_SCK  18
#define TFT_MOSI 23
#define TFT_CS   32
#define TFT_DC   17
#define TFT_RST  16
#define TFT_BL   25

// RFID MFRC522
#define RFID_SS  33
#define RFID_RST 14

// DFPlayer Mini
#define DF_RX 26
#define DF_TX 27

// Start Button
#define START_BUTTON 13

// SDP810
#define SDP810_ADDR 0x25

// FSR threshold
#define FSR1_THRESHOLD 5000

// XI:ON CPR final voice map: /MP3/0001.mp3 - /MP3/0024.mp3
#define TRAINING_START_TRACK       1
#define RFID_TAG_PROMPT_TRACK      2
#define STUDENT1_IDENTIFIED_TRACK  3
#define STUDENT2_IDENTIFIED_TRACK  4
#define FASTER_TRACK               5
#define SLOWER_TRACK               6
#define PRESS_HARDER_TRACK         7
#define PRESS_LIGHTER_TRACK        8
#define POSITION_CENTER_TRACK      9
#define CORRECT_POSITION_TRACK     10
#define CPR_30_COMPLETE_TRACK      11
#define BREATH_1_DETECTED_TRACK    12
#define BREATH_2_DETECTED_TRACK    13
#define BREATH_NOT_DETECTED_TRACK  14
#define BREATHS_COMPLETE_TRACK     15
#define SWITCH_VOICE_TRACK         16
#define NEXT_STUDENT_RFID_TRACK    17
#define SWITCH_COMPLETE_TRACK      18
#define FINISH_VOICE_TRACK         19
#define RFID_ERROR_TRACK           20
#define CHECK_POSITION_TRACK       21
#define START_CPR_TRACK            22
#define PREPARE_BREATH_TRACK       23
#define PREPARE_TRAINING_TRACK     24

#define FSR1_AUDIO_THRESHOLD 4000

// 1st-pass FSR detection thresholds from Baseline P95 vs. two trainees' CPR P95.
// FSR1 is intentionally disabled pending sensor/placement verification.
const int32_t FSR_THRESHOLD[9] = {
  0,      // FSR1: HOLD / not evaluated
  2716,   // FSR2
  2712,   // FSR3
  404,    // FSR4
  8466,   // FSR5
  1942,   // FSR6
  1232,   // FSR7
  5988,   // FSR8
  850     // FSR9
};

// ================================================
// 2. OBJECTS
// ================================================

Adafruit_ST7789 tft =
  Adafruit_ST7789(TFT_CS, TFT_DC, TFT_RST);

Adafruit_ADS1115 ads1;  // 0x48: FSR1-FSR4
Adafruit_ADS1115 ads2;  // 0x49: FSR5-FSR8
Adafruit_ADS1115 ads3;  // 0x4A: FSR9
Adafruit_VL53L0X tof;

MFRC522 rfid(RFID_SS, RFID_RST);

HardwareSerial dfSerial(2);
DFRobotDFPlayerMini dfPlayer;

// ================================================
// 3. SENSOR STATUS
// ================================================

bool adsReady = false; // true only when all three ADCs initialize
bool ads1Ready = false;
bool ads2Ready = false;
bool ads3Ready = false;
int16_t fsrRaw[9] = {0};
float fsrVoltage[9] = {0.0f};
bool tofReady = false;
bool rfidReady = false;
bool audioReady = false;
bool sdpReady = false;

bool tofValid = false;
uint32_t tofInvalidCount = 0;
uint8_t lastToFRangeStatus = 255;

// Screen status
bool dashboardActive = false;
enum ScreenState { SCREEN_LOGO, SCREEN_RFID, SCREEN_CPR, SCREEN_BREATH };
ScreenState screenState = SCREEN_LOGO;

// ================================================
// 4. SENSOR DATA
// ================================================

// FSR 1, 2
int16_t fsr1Raw = 0;
int16_t fsr2Raw = 0;

float fsr1Voltage = 0;
float fsr2Voltage = 0;

// ToF
uint16_t distanceMM = 0;

// Fixed ToF baseline calculated from three 60-second stationary trials.
const float TOF_BASELINE_MM = 190.30f;
const float TOF_NOISE_DEADBAND_MM = 5.0f;
float tofPreviousDistanceMM = 0.0f;
bool tofPreviousDistanceReady = false;
float tofStepDeltaMM = 0.0f;
float tofDepthMM = 0.0f;

// SDP810 differential pressure
int16_t sdpPressureRaw = 0;
int16_t sdpTemperatureRaw = 0;
float sdpPressurePa = 0.0f;
float sdpTemperatureC = 0.0f;
bool sdpDataValid = false;

// RFID
String lastUID = "Waiting...";

// Cached values prevent full-field redraws and visible number flicker.
String lastLCDTimeText = "";
String lastLCDCountText = "";
String lastLCDSpeedText = "";
String lastLCDPressureText = "";
int16_t fsrDisplayCache[9] = {-1,-1,-1,-1,-1,-1,-1,-1,-1};

// Audio
int audioVolume = 30;

bool correctPositionTriggered = false;
bool fsrAudioTriggered = false;
bool breathAudioTriggered = false;
const float BREATH_AUDIO_THRESHOLD_PA = -0.15f;  // Count when pressure <= -0.1 Pa
const float BREATH_AUDIO_RESET_PA = -0.05f;      // Re-arm when pressure > -0.05 Pa

// Compression tracking uses 15 mm start detection and 10 mm release re-arm; count at peak >= 30 mm.
// Target depth range: 30-50 mm (3-5 cm).
const float CPR_DETECT_DEPTH_MM = 15.0f;
const float CPR_COUNT_DEPTH_MM = 30.0f;
const float CPR_RELEASE_DEPTH_MM = 10.0f;
const float CPR_COUNT_RELEASE_MM = 13.0f;
const float CPR_GOOD_DEPTH_MIN_MM = 50.0f;
const float CPR_GOOD_DEPTH_MAX_MM = 60.0f;
const float CPR_FEEDBACK_DEPTH_MIN_MM = 35.0f;
const float CPR_FEEDBACK_DEPTH_MAX_MM = 65.0f;
const unsigned long CPR_MIN_INTERVAL_MS = 200;
const uint8_t CPR_TARGET_COMPRESSIONS = 30;
const uint8_t CPR_TARGET_BREATHS = 2;

bool compressionArmed = true;
uint8_t compressionCount = 0;
uint8_t breathCount = 0;
bool ventilationPhase = false;
float compressionPeakMM = 0;
bool compressionRecoilSeen = false;
uint8_t pendingRecoilStudent = 0;
unsigned long lastCountedCompressionMs = 0;
unsigned long lastCompressionAt = 0;          // Start time of previous valid compression
unsigned long currentCompressionStartMs = 0;  // Start time of current compression
unsigned long compressionIntervals[3] = {0, 0, 0};
uint8_t intervalIndex = 0;
uint8_t intervalCount = 0;
float compressionRateCPM = 0.0f;
String depthFeedback = "WAITING";
String rateFeedback = "WAITING";

void processCompression();
void processBreathDetection();
// Audio prompt scheduler: avoid cutting off spoken prompts.
unsigned long lastSwitchPromptMs = 0;
unsigned long lastBreathPromptMs = 0;
unsigned long pendingBreathsCompleteAt = 0;
unsigned long pendingNextStudentPromptAt = 0;
unsigned long pendingTrainingRFIDPromptAt = 0;
unsigned long pendingStudentIdentifiedAt = 0;
int pendingStudentIdentifiedTrack = 0;
unsigned long audioProtectedUntilMs = 0;
unsigned long lastFeedbackAudioMs = 0;
unsigned long lastBreathMissPromptMs = 0;
const unsigned long AUDIO_FEEDBACK_COOLDOWN_MS = 3500UL;
const unsigned long AUDIO_CLIP_GAP_MS = 5000UL; // Leave time for the preceding spoken prompt

extern bool awaitingSwitch;
extern int activeStudent;

void playPriorityPrompt(int track, const char* description) {
  if (!audioReady || track < 1 || track > 24) return;
  dfPlayer.playMp3Folder(track);
  audioProtectedUntilMs = millis() + AUDIO_FEEDBACK_COOLDOWN_MS;
  Serial.print("PRIORITY AUDIO #");
  Serial.print(track);
  Serial.print(": ");
  Serial.println(description);
}

void playFeedbackPrompt(int track, const char* description) {
  unsigned long now = millis();
  if (!audioReady || now < audioProtectedUntilMs) return;
  if (now - lastFeedbackAudioMs < AUDIO_FEEDBACK_COOLDOWN_MS) return;
  if (awaitingSwitch) return;
  dfPlayer.playMp3Folder(track);
  lastFeedbackAudioMs = now;
  audioProtectedUntilMs = now + AUDIO_FEEDBACK_COOLDOWN_MS;
  Serial.print("FEEDBACK AUDIO #");
  Serial.print(track);
  Serial.print(": ");
  Serial.println(description);
}

void servicePriorityPrompts() {
  if (!audioReady) return;
  unsigned long now = millis();

  if (pendingTrainingRFIDPromptAt && (long)(now - pendingTrainingRFIDPromptAt) >= 0) {
    pendingTrainingRFIDPromptAt = 0;
    playPriorityPrompt(RFID_TAG_PROMPT_TRACK, "scan RFID card");
    return;
  }

  if (pendingNextStudentPromptAt && (long)(now - pendingNextStudentPromptAt) >= 0) {
    pendingNextStudentPromptAt = 0;
    playPriorityPrompt(NEXT_STUDENT_RFID_TRACK, "next student scan RFID");
    return;
  }

  if (pendingStudentIdentifiedAt && (long)(now - pendingStudentIdentifiedAt) >= 0) {
    pendingStudentIdentifiedAt = 0;
    if (pendingStudentIdentifiedTrack >= 1 && pendingStudentIdentifiedTrack <= 24) {
      playPriorityPrompt(pendingStudentIdentifiedTrack, "student identified after switch");
      pendingStudentIdentifiedTrack = 0;
    }
    return;
  }

  if (pendingBreathsCompleteAt && (long)(now - pendingBreathsCompleteAt) >= 0) {
    pendingBreathsCompleteAt = 0;
    playPriorityPrompt(BREATHS_COMPLETE_TRACK, "two breaths complete; resume compressions");
    drawDashboard();
    return;
  }

  if (awaitingSwitch && lastSwitchPromptMs == 0) {
    playPriorityPrompt(SWITCH_VOICE_TRACK, "students switch");
    lastSwitchPromptMs = now ? now : 1;
    pendingNextStudentPromptAt = now + AUDIO_CLIP_GAP_MS;
    return;
  }

  if (ventilationPhase && activeStudent != 0 && lastBreathPromptMs == 0) {
    playPriorityPrompt(CPR_30_COMPLETE_TRACK, "30 compressions complete; give two breaths");
    lastBreathPromptMs = now ? now : 1;
    return;
  }

  // Announce a missed breath once after a reasonable waiting interval.
  if (ventilationPhase && activeStudent != 0 && breathCount < CPR_TARGET_BREATHS &&
      lastBreathPromptMs != 0 && lastBreathMissPromptMs == 0 &&
      now - lastBreathPromptMs >= 6000UL) {
    playPriorityPrompt(BREATH_NOT_DETECTED_TRACK, "breath not detected; try again");
    lastBreathMissPromptMs = now ? now : 1;
  }
}

// ================================================
// 5. BUTTON SETTINGS
// ================================================

bool lastButtonReading = HIGH;
bool stableButtonState = HIGH;

unsigned long lastDebounceTime = 0;

const unsigned long debounceDelay = 50;

// ================================================
// 6. TIMING
// ================================================

unsigned long lastADC = 0;
unsigned long lastToF = 0;
unsigned long lastRFID = 0;
unsigned long lastLCD = 0;
unsigned long lastSDP = 0;

const unsigned long ADC_INTERVAL = 100;
const unsigned long TOF_INTERVAL = 50;  // 20 Hz target for compression-cycle detection
const unsigned long RFID_INTERVAL = 50;
const unsigned long LCD_INTERVAL = 200; // Reduce SPI redraw load; layout unchanged
const unsigned long SDP_INTERVAL = 50; // Faster breath sampling
const unsigned long SENSOR_LOG_INTERVAL = 1000;
unsigned long lastFSRLog = 0, lastToFLog = 0, lastSDPLog = 0;

// ================================================
// 6A. BLE + SESSION ACCUMULATION
// ================================================
// Web Bluetooth: service UUID and characteristic UUID must match the website.
#define CPR_SERVICE_UUID "f7e10001-6b39-4e2e-9c2a-11c0de000001"
#define CPR_DATA_UUID    "f7e10002-6b39-4e2e-9c2a-11c0de000001"
#define CPR_CMD_UUID     "f7e10003-6b39-4e2e-9c2a-11c0de000001"

BLECharacteristic* bleData = nullptr;
bool bleConnected = false;
bool sessionFinished = false;
unsigned long sessionStartedAt = 0;
unsigned long sessionDurationMs = 0;
uint32_t sessionNumber = 0;
uint32_t fsrSamples = 0, tofSamples = 0;
double fsr1Sum = 0, fsr2Sum = 0, tofSumMM = 0;
int16_t fsr1Peak = 0, fsr2Peak = 0;
uint16_t tofMinMM = 65535, tofMaxMM = 0;
String sessionUIDs = "";

// RFID UID determines which student's raw samples are accumulated.
// Scan a tag after starting a session and again whenever students switch.
const String ST1_UID = "89BC3C8E";
const String ST2_UID = "87BC3C8E";
int activeStudent = 0;  // 0 = no recognized student, 1 = ST1, 2 = ST2
const unsigned long TURN_DURATION_MS = 120000UL;
// SWITCH_VOICE_TRACK (16) and FINISH_VOICE_TRACK (19) are defined
// in the voice-map macros above. Do not redeclare them here.
unsigned long turnStartedAt = 0;
bool awaitingSwitch = false;
int previousStudent = 0;
unsigned long switchDueAt = 0;
unsigned long switchGapTotalMs = 0;
unsigned long switchGapLastMs = 0;
unsigned int completedSwitches = 0;
String switchGapHistoryMs = ""; // comma-separated gaps in chronological order

// FSR position evaluation only (all nine channels).
float positionBaseline[9] = {0};
uint8_t positionBaselineSamples = 0;
float positionPeaks[9] = {0};
bool positionHasSample = false;
unsigned long positionLastADC = 0;
uint8_t positionLastStudent = 0;

void capturePositionSample() {
  if (!adsReady || !positionBaselineSamples) return;
  for (int i=0;i<9;i++) {
    float v = (float)fsrRaw[i] - positionBaseline[i];
    if (v > positionPeaks[i]) positionPeaks[i] = v;
  }
  positionHasSample = true;
}

struct StudentStats {
  uint32_t fsrSamples = 0;
  uint32_t tofSamples = 0;
  double fsr1Sum = 0;
  double fsr2Sum = 0;
  double tofSumMM = 0;
  int16_t fsr1Peak = 0;
  int16_t fsr2Peak = 0;
  uint16_t tofMinMM = 65535;
  uint16_t tofMaxMM = 0;
  uint32_t compressionTotal = 0, goodDepthTotal = 0, fullRecoilTotal = 0;
  uint32_t goodPositionCount = 0, positionMeasuredCount = 0;
  uint32_t breathTotal = 0, rateIntervals = 0;
  double depthPeakSumMM = 0, rateIntervalSumMs = 0;
  String depthPeaksMM = "";
  // Actual active turn duration for this student (milliseconds).
  uint32_t turnDurationMs = 0;
};
StudentStats st1Stats, st2Stats;

StudentStats* currentStats() {
  if (activeStudent == 1) return &st1Stats;
  if (activeStudent == 2) return &st2Stats;
  return nullptr;
}

String studentJSON(const StudentStats& s, const String& uid) {
  String j = "{\"uid\":\"" + uid + "\"";
  j += ",\"turnDurationMs\":" + String(s.turnDurationMs);
  j += ",\"turnDurationSec\":" + String(s.turnDurationMs / 1000.0f, 1);
  j += ",\"fsrSamples\":" + String(s.fsrSamples);
  j += ",\"fsr1MeanRaw\":" + String(s.fsrSamples ? s.fsr1Sum / s.fsrSamples : 0, 2);
  j += ",\"fsr2MeanRaw\":" + String(s.fsrSamples ? s.fsr2Sum / s.fsrSamples : 0, 2);
  j += ",\"fsr1PeakRaw\":" + String(s.fsr1Peak);
  j += ",\"fsr2PeakRaw\":" + String(s.fsr2Peak);
  j += ",\"tofSamples\":" + String(s.tofSamples);
  j += ",\"tofMeanMm\":" + String(s.tofSamples ? s.tofSumMM / s.tofSamples : 0, 2);
  j += ",\"tofMinMm\":" + String(s.tofSamples ? s.tofMinMM : 0);
  j += ",\"tofMaxMm\":" + String(s.tofMaxMM);
  j += ",\"compressionCount\":" + String(s.compressionTotal);
  j += ",\"goodPositionCount\":" + String(s.goodPositionCount);
  j += ",\"positionMeasuredCount\":" + String(s.positionMeasuredCount);
  j += ",\"positionAccuracyPct\":";
  j += (s.compressionTotal && s.positionMeasuredCount) ? String(100.0 * s.goodPositionCount / s.compressionTotal, 2) : String("null");
  j += ",\"goodDepthCount\":" + String(s.goodDepthTotal);
  j += ",\"recoilCount\":" + String(s.fullRecoilTotal);
  j += ",\"breathCount\":" + String(s.breathTotal);
  j += ",\"averageDepthMm\":" + String(s.compressionTotal ? s.depthPeakSumMM / s.compressionTotal : 0, 2);
  j += ",\"depthCompliancePct\":" + String(s.compressionTotal ? 100.0 * s.goodDepthTotal / s.compressionTotal : 0, 2);
  j += ",\"recoilPct\":" + String(s.compressionTotal ? 100.0 * s.fullRecoilTotal / s.compressionTotal : 0, 2);
  j += ",\"rateCpm\":" + String(s.rateIntervals ? 60000.0 * s.rateIntervals / s.rateIntervalSumMs : 0, 2);
  j += ",\"depthPeaksMm\":[" + s.depthPeaksMM + "]";
  j += "}";
  return j;
}
volatile bool sendRequested = false;

class CPRServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer*) override { bleConnected = true; }
  void onDisconnect(BLEServer* server) override {
    bleConnected = false;
    server->getAdvertising()->start();
  }
};
class CPRCommandCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* c) override {
    String cmd = String(c->getValue().c_str());
    cmd.trim();
    if (cmd.equalsIgnoreCase("GET")) sendRequested = true;
  }
};

void initBLE() {
  BLEDevice::init("XI:ON CPR");
  BLEServer* server = BLEDevice::createServer();
  server->setCallbacks(new CPRServerCallbacks());
  BLEService* service = server->createService(CPR_SERVICE_UUID);
  bleData = service->createCharacteristic(CPR_DATA_UUID,
    BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  bleData->addDescriptor(new BLE2902());
  bleData->setValue("READY");
  BLECharacteristic* cmd = service->createCharacteristic(CPR_CMD_UUID,
    BLECharacteristic::PROPERTY_WRITE);
  cmd->setCallbacks(new CPRCommandCallbacks());
  service->start();
  BLEAdvertising* advertising = server->getAdvertising();
  advertising->addServiceUUID(CPR_SERVICE_UUID);
  advertising->start();
  Serial.println("BLE advertising: XI:ON CPR");
}

void resetSession() {
  fsrSamples = tofSamples = 0;
  fsr1Sum = fsr2Sum = tofSumMM = 0;
  fsr1Peak = fsr2Peak = 0;
  tofMinMM = 65535; tofMaxMM = 0;
  sessionUIDs = "";
  lastUID = "Waiting...";
  fsr1Raw = fsr2Raw = 0;
  fsr1Voltage = fsr2Voltage = 0;
  for (int i = 0; i < 9; i++) { fsrRaw[i] = 0; fsrVoltage[i] = 0.0f; }
  distanceMM = 0;
  tofDepthMM = 0.0f;
  tofValid = false;
  sdpPressureRaw = 0;
  sdpTemperatureRaw = 0;
  sdpPressurePa = 0.0f;
  sdpTemperatureC = 0.0f;
  sdpDataValid = false;
  correctPositionTriggered = false;
  fsrAudioTriggered = false;
  breathAudioTriggered = false;
  pendingRecoilStudent = 0;
  lastSwitchPromptMs = lastBreathPromptMs = pendingBreathsCompleteAt = audioProtectedUntilMs = 0;
  compressionArmed = true;
  tofPreviousDistanceReady = false;
  tofPreviousDistanceMM = 0.0f;
  tofStepDeltaMM = 0.0f;
  tofDepthMM = 0.0f;
  compressionCount = 0;
  breathCount = 0;
  ventilationPhase = false;
  compressionPeakMM = 0; compressionRecoilSeen = false; lastCountedCompressionMs = 0;
  lastCompressionAt = 0;
  currentCompressionStartMs = 0;
  compressionIntervals[0] = compressionIntervals[1] = compressionIntervals[2] = 0;
  intervalIndex = 0;
  intervalCount = 0;
  compressionRateCPM = 0.0f;
  depthFeedback = "WAITING";
  rateFeedback = "WAITING";
  activeStudent = 0;
  turnStartedAt = 0;
  awaitingSwitch = false;
  previousStudent = 0;
  switchDueAt = 0;
  switchGapTotalMs = 0;
  switchGapLastMs = 0;
  completedSwitches = 0;
  switchGapHistoryMs = "";
  positionBaselineSamples = 0;
  positionHasSample = false;
  positionLastADC = 0;
  positionLastStudent = 0;
  for (int i=0;i<9;i++) { positionBaseline[i]=0; positionPeaks[i]=0; }
  st1Stats = StudentStats();
  st2Stats = StudentStats();
  Serial.println("NEW SESSION: RFID cleared, ST1=0, ST2=0");
  sessionDurationMs = 0;
  sessionFinished = false;
  sendRequested = false;
  sessionStartedAt = millis();
  sessionNumber++;
}

void recordFSR() {
  fsrSamples++;
  fsr1Sum += fsr1Raw;
  fsr2Sum += fsr2Raw;
  if (fsr1Raw > fsr1Peak) fsr1Peak = fsr1Raw;
  if (fsr2Raw > fsr2Peak) fsr2Peak = fsr2Raw;
  StudentStats* s = currentStats();
  if (s) {
    s->fsrSamples++;
    s->fsr1Sum += fsr1Raw;
    s->fsr2Sum += fsr2Raw;
    if (fsr1Raw > s->fsr1Peak) s->fsr1Peak = fsr1Raw;
    if (fsr2Raw > s->fsr2Peak) s->fsr2Peak = fsr2Raw;
  }
}
void recordToF() {
  if (!tofValid) return;
  tofSamples++;
  tofSumMM += distanceMM;
  if (distanceMM < tofMinMM) tofMinMM = distanceMM;
  if (distanceMM > tofMaxMM) tofMaxMM = distanceMM;
  StudentStats* s = currentStats();
  if (s) {
    s->tofSamples++;
    s->tofSumMM += distanceMM;
    if (distanceMM < s->tofMinMM) s->tofMinMM = distanceMM;
    if (distanceMM > s->tofMaxMM) s->tofMaxMM = distanceMM;
  }
}

// The values are raw session statistics, NOT calibrated CPR depth/rate/quality.
String buildSessionJSON() {
  String j = "{\"version\":1,\"session\":" + String(sessionNumber);
  j += ",\"durationMs\":" + String(sessionDurationMs);
  j += ",\"fsrSamples\":" + String(fsrSamples);
  j += ",\"fsr1MeanRaw\":" + String(fsrSamples ? fsr1Sum/fsrSamples : 0, 2);
  j += ",\"fsr2MeanRaw\":" + String(fsrSamples ? fsr2Sum/fsrSamples : 0, 2);
  j += ",\"fsr1PeakRaw\":" + String(fsr1Peak);
  j += ",\"fsr2PeakRaw\":" + String(fsr2Peak);
  j += ",\"fsrRaw9\":";
  j += "[";
  for (int i = 0; i < 9; i++) { if (i) j += ","; j += String(fsrRaw[i]); }
  j += "]";
  j += ",\"fsrVoltage9\":";
  j += "[";
  for (int i = 0; i < 9; i++) { if (i) j += ","; j += String(fsrVoltage[i], 4); }
  j += "]";
  j += ",\"tofSamples\":" + String(tofSamples);
  j += ",\"tofMeanMm\":" + String(tofSamples ? tofSumMM/tofSamples : 0, 2);
  j += ",\"tofMinMm\":" + String(tofSamples ? tofMinMM : 0);
  j += ",\"tofMaxMm\":" + String(tofMaxMM);
  j += ",\"rfidUIDs\":\"" + sessionUIDs + "\"";
  j += ",\"A\":" + studentJSON(st1Stats, ST1_UID);
  j += ",\"B\":" + studentJSON(st2Stats, ST2_UID);
  j += ",\"switchCount\":" + String(completedSwitches);
  j += ",\"lastSwitchGapMs\":" + String(switchGapLastMs);
  j += ",\"avgSwitchGapMs\":" + String(completedSwitches ? switchGapTotalMs / completedSwitches : 0);
  j += ",\"switchGapsMs\":[" + switchGapHistoryMs + "]";
  j += "}";
  return j;
}

// Notifications use <= 20 bytes for compatibility with the default BLE MTU.
// Protocol: BEGIN:<byteLength> , payload fragments, END
void sendSessionBLE() {
  if (!bleConnected || !bleData || !sessionFinished) return;
  String payload = buildSessionJSON();
  String header = "BEGIN:" + String(payload.length());
  bleData->setValue(header.c_str()); bleData->notify(); delay(80);
  for (size_t i=0; i<payload.length(); i+=20) {
    if (!bleConnected) return;
    String part = payload.substring(i, i+20);
    bleData->setValue((uint8_t*)part.c_str(), part.length());
    bleData->notify(); delay(65);
  }
  bleData->setValue("END"); bleData->notify();
  Serial.println("BLE session sent: " + payload);
}

// ================================================
// 7. LCD COLORS
// ================================================

// Refined dark navy + teal UI palette (RGB565)
#define COLOR_BG       0xFFFF  // unified white screen background
#define COLOR_BLACK    0x0000
#define COLOR_WHITE    0xFFFF
#define COLOR_CYAN     0x116B  // deep navy text/accent
#define COLOR_GREEN    0x2589
#define COLOR_YELLOW   0xFDC0
#define COLOR_RED      0xD104  // XION red
#define COLOR_NAVY     0x116B
#define COLOR_GRAY     0xC618
#define COLOR_CARD     0xF7BE  // same light-gray card on every screen
#define COLOR_MUTED    0x6B4D

// ================================================
// 8. START SCREEN
// ================================================

void drawCenteredText(String text, int centerX, int y, uint8_t textSize, uint16_t color);

// The supplied logo is tightly cropped to its actual artwork and kept at
// its original 284:76 aspect ratio. White pixels blend into the white screen.
void drawScaledXionLogo(int x, int y, int outW, int outH) {
  const int srcW = 284;
  const int srcH = 76;
  for (int dy = 0; dy < outH; dy++) {
    int sy = (long)dy * srcH / outH;
    for (int dx = 0; dx < outW; dx++) {
      int sx = (long)dx * srcW / outW;
      uint16_t pixel = pgm_read_word(&XION_LOGO[sy * srcW + sx]);
      tft.drawPixel(x + dx, y + dy, pixel);
    }
  }
}

void drawStartScreen() {
  screenState = SCREEN_LOGO;
  dashboardActive = false;
  tft.fillScreen(COLOR_BG);
  drawScaledXionLogo(15, 112, 210, 56);
  tft.drawFastHLine(42, 194, 156, COLOR_RED);
  drawCenteredText("SMART CPR TRAINING", 120, 210, 1, COLOR_CYAN);
  drawCenteredText("XI:ON", 120, 230, 1, COLOR_MUTED);
}

// Draw text with its horizontal center aligned to centerX.
void drawCenteredText(String text, int centerX, int y, uint8_t textSize, uint16_t color) {
  int16_t x1, y1;
  uint16_t textW, textH;
  tft.setTextSize(textSize);
  tft.setTextColor(color);
  tft.getTextBounds(text.c_str(), 0, y, &x1, &y1, &textW, &textH);
  int x = centerX - (int)textW / 2;
  tft.setCursor(x, y);
  tft.print(text);
}

void drawRFIDScreen() {
  screenState = SCREEN_RFID;
  tft.fillScreen(COLOR_BG);
  tft.setTextWrap(false);
  tft.fillRoundRect(12, 6, 216, 28, 8, COLOR_RED);
  drawCenteredText(awaitingSwitch ? "STUDENT CHANGE" : "STUDENT CHECK-IN",
                   120, 14, 1, COLOR_WHITE);
  tft.fillRoundRect(12, 40, 216, 242, 14, COLOR_CARD);
  tft.drawRoundRect(12, 40, 216, 242, 14, COLOR_GRAY);
  drawCenteredText("XION SMART CPR", 120, 57, 1, COLOR_MUTED);
  tft.drawCircle(120, 126, 31, COLOR_RED);
  tft.drawCircle(120, 126, 23, COLOR_RED);
  tft.fillCircle(120, 126, 5, COLOR_RED);
  tft.drawFastHLine(120, 102, 2, COLOR_RED);
  tft.drawFastHLine(120, 148, 2, COLOR_RED);
  drawCenteredText("SCAN STUDENT TAG", 120, 184, 2, COLOR_CYAN);
  drawCenteredText(rfidReady ? "READY" : "RFID NOT READY", 120, 220, 1,
                   rfidReady ? COLOR_GREEN : COLOR_RED);
  if (awaitingSwitch) {
    drawCenteredText(previousStudent == 1 ? "NEXT: SCAN ST 2" : "NEXT: SCAN ST 1",
                     120, 254, 1, COLOR_RED);
  }
}

void drawDashboard() {
  screenState = SCREEN_CPR;
  tft.fillScreen(COLOR_BG);
  tft.setTextWrap(false);
  tft.fillRoundRect(12, 6, 216, 34, 9, COLOR_RED);
  drawCenteredText(activeStudent == 2 ? "ST 2" : "ST 1", 120, 15, 2, COLOR_WHITE);

  tft.fillRoundRect(12, 45, 216, 43, 9, COLOR_CARD);
  tft.fillRoundRect(12, 93, 216, 51, 9, COLOR_CARD);
  tft.fillRoundRect(12, 149, 216, 43, 9, COLOR_CARD);
  tft.fillRoundRect(12, 197, 216, 115, 9, COLOR_CARD);

  drawCenteredText("TIME", 120, 49, 1, COLOR_MUTED);
  drawCenteredText("COUNT  /  DEPTH", 120, 97, 1, COLOR_MUTED);
  drawCenteredText("COMPRESSION SPEED", 120, 153, 1, COLOR_MUTED);
  drawCenteredText("PRESSURE MAP  |  RAW / THRESHOLD", 120, 201, 1, COLOR_MUTED);

  lastLCDTimeText = "";
  lastLCDCountText = "";
  lastLCDSpeedText = "";
  lastLCDPressureText = "";
  for (int i = 0; i < 9; i++) fsrDisplayCache[i] = -1;
  updateLCD();
}

void drawBreathScreen() {
  screenState = SCREEN_BREATH;
  tft.fillScreen(COLOR_BG);
  tft.setTextWrap(false);
  tft.fillRoundRect(12, 12, 216, 36, 9, COLOR_RED);
  drawCenteredText(activeStudent == 2 ? "ST 2" : "ST 1", 120, 21, 2, COLOR_WHITE);

  tft.fillRoundRect(12, 65, 216, 82, 10, COLOR_CARD);
  tft.fillRoundRect(12, 157, 216, 68, 10, COLOR_CARD);
  tft.fillRoundRect(12, 235, 216, 55, 10, COLOR_CARD);

  drawCenteredText("GIVE BREATHS", 120, 79, 2, COLOR_CYAN);
  drawCenteredText("0 / 2", 120, 111, 3, COLOR_RED);
  drawCenteredText("VENTILATION COUNT", 120, 169, 1, COLOR_MUTED);
  String timerText = "TIME " + formatTurnTime(turnStartedAt ? millis() - turnStartedAt : 0);
  drawCenteredText(timerText, 120, 253, 2, COLOR_CYAN);
}

void printStatus(int x, int y, bool ready) {

  tft.fillRect(x, y, 38, 12, COLOR_BG);

  tft.setCursor(x, y);
  tft.setTextSize(1);

  if (ready) {
    tft.setTextColor(COLOR_GREEN);
    tft.print("OK");
  } else {
    tft.setTextColor(COLOR_RED);
    tft.print("ERROR");
  }
}

void printToFStatus(int x, int y) {
  // Distinguish sensor initialization from a valid live ranging result.
  tft.fillRect(x, y, 50, 12, COLOR_BG);
  tft.setCursor(x, y);
  tft.setTextSize(1);

  if (!tofReady) {
    tft.setTextColor(COLOR_RED);
    tft.print("ERROR");
  } else if (!tofValid) {
    tft.setTextColor(COLOR_RED);
    tft.print("INVALID");
  } else {
    tft.setTextColor(COLOR_GREEN);
    tft.print(distanceMM);
    tft.print("mm");
  }
}

void updateSensorStatus() {
  printStatus(31, 59, adsReady);
  printToFStatus(101, 59);
  printStatus(171, 59, rfidReady);
  printStatus(241, 59, sdpReady);
}

// ================================================
// 11. READ ALL 9 FSR CHANNELS
// ================================================

void readADC() {

  // Read each available ADC independently; one missing module must not
  // prevent the other connected modules from being sampled.

  // PCB-confirmed mapping:
  // ADS1 0x48 A0-A3 -> FSR1-FSR4
  // ADS2 0x49 A0-A3 -> FSR5-FSR8
  // ADS3 0x4A A0     -> FSR9
  if (ads1Ready) {
    for (int ch = 0; ch < 4; ch++) {
      fsrRaw[ch] = ads1.readADC_SingleEnded(ch);
      fsrVoltage[ch] = ads1.computeVolts(fsrRaw[ch]);
    }
  }
  if (ads2Ready) {
    for (int ch = 0; ch < 4; ch++) {
      fsrRaw[4 + ch] = ads2.readADC_SingleEnded(ch);
      fsrVoltage[4 + ch] = ads2.computeVolts(fsrRaw[4 + ch]);
    }
  }
  if (ads3Ready) {
    fsrRaw[8] = ads3.readADC_SingleEnded(0);
    fsrVoltage[8] = ads3.computeVolts(fsrRaw[8]);
  }

  // Backward compatibility with the existing CPR logic and web fields.
  fsr1Raw = fsrRaw[0];
  fsr2Raw = fsrRaw[1];
  fsr1Voltage = fsrVoltage[0];
  fsr2Voltage = fsrVoltage[1];

  if (millis() - lastFSRLog >= SENSOR_LOG_INTERVAL) {
    lastFSRLog = millis();
    Serial.println("\n========== 9-CHANNEL FSR DATA ==========");
    for (int i = 0; i < 9; i++) {
      Serial.print("FSR"); Serial.print(i + 1);
      Serial.print(" RAW: "); Serial.print(fsrRaw[i]);
      Serial.print(" | VOLTAGE: "); Serial.print(fsrVoltage[i], 4);
      Serial.println(" V");
    }
  }

  recordFSR();
  // Establish baseline from up to ten idle scans before the first turn.
  if (adsReady && activeStudent == 0 && !awaitingSwitch && dashboardActive) {
    if (positionBaselineSamples < 10) {
      ++positionBaselineSamples;
      for (int i=0;i<9;i++) positionBaseline[i] += ((float)fsrRaw[i]-positionBaseline[i])/positionBaselineSamples;
    }
  }
  positionLastADC = millis();
  positionLastStudent = activeStudent;
  if (activeStudent && !awaitingSwitch && !ventilationPhase && !compressionArmed) capturePositionSample();

  // Audio feedback is generated from CPR depth/rate state.
  // Position tracks 9/10/21 are reserved until a validated 3x3 FSR location classifier is added.
}


// ================================================
// 12. READ TOF
// ================================================

void readToF() {

  if (!tofReady) return;

  VL53L0X_RangingMeasurementData_t measure;
  tof.rangingTest(&measure, false);

  if (measure.RangeStatus == 0 && measure.RangeMilliMeter > 0) {
    distanceMM = measure.RangeMilliMeter;
    tofValid = true;
    tofInvalidCount = 0;

    // Positive displacement means the measured distance is shorter than baseline.
    float displacementMM = TOF_BASELINE_MM - (float)distanceMM;
    tofDepthMM = (displacementMM <= TOF_NOISE_DEADBAND_MM) ? 0.0f : displacementMM;

    // Consecutive-sample delta is diagnostic only; counting uses fixed-baseline displacement.
    tofStepDeltaMM = 0.0f;
    if (tofPreviousDistanceReady) {
      tofStepDeltaMM = tofPreviousDistanceMM - (float)distanceMM;
    }

    recordToF();

    if (millis() - lastToFLog >= SENSOR_LOG_INTERVAL) {
      lastToFLog = millis();
      Serial.print("TOF: ");
      Serial.print(distanceMM);
      Serial.print(" mm | FIXED BASELINE: ");
      Serial.print(TOF_BASELINE_MM, 4);
      Serial.print(" mm | DISPLACEMENT: ");
      Serial.print(displacementMM, 1);
      Serial.print(" mm | COUNT DEPTH: ");
      Serial.print(tofDepthMM, 1);
      Serial.println(" mm");
    }

    if (pendingRecoilStudent) {
      if (pendingRecoilStudent != activeStudent || tofDepthMM >= CPR_DETECT_DEPTH_MM) {
        pendingRecoilStudent = 0;
      } else if (tofDepthMM < CPR_RELEASE_DEPTH_MM) {
        StudentStats* st = currentStats();
        if (st) st->fullRecoilTotal++;
        pendingRecoilStudent = 0;
      }
    }
    processCompression();

    // Complete a compression after the mannequin returns within the relaxed release threshold.
    // Count is based on peak depth; CPM is already measured start-to-start for every detected cycle.
    if (!compressionArmed && tofDepthMM <= CPR_COUNT_RELEASE_MM) {
      unsigned long releaseTimeMs = millis();
      bool validCompression = (compressionPeakMM >= CPR_COUNT_DEPTH_MM);

      // Evaluate the completed compression using its peak depth.
      // A peak below 30 mm is not counted and prompts the user to press deeper.
      // A peak from 30-50 mm is in the target range; above 50 mm prompts lighter pressure.
      if (compressionPeakMM < CPR_FEEDBACK_DEPTH_MIN_MM) {
        playFeedbackPrompt(PRESS_HARDER_TRACK, "compress deeper");
      } else if (compressionPeakMM > CPR_FEEDBACK_DEPTH_MAX_MM) {
        playFeedbackPrompt(PRESS_LIGHTER_TRACK, "compress shallower");
      }

      if (validCompression) {
        compressionCount++;
      }

      // Cadence feedback is independent of depth validity: every detected
      // compression cycle contributes to the compression rhythm.
      if (compressionRateCPM > 0) {
        rateFeedback = compressionRateCPM < 90 ? "FASTER" :
                       compressionRateCPM >= 130 ? "SLOWER" : "GOOD RATE";

        if (compressionRateCPM < 90) {
          playFeedbackPrompt(FASTER_TRACK, "increase compression rate");
        } else if (compressionRateCPM >= 130) {
          playFeedbackPrompt(SLOWER_TRACK, "decrease compression rate");
        }
      } else {
        rateFeedback = "MEASURING";
      }

      Serial.printf("COMPRESSION %u/%u | peak depth %.1f mm | rate %.1f cpm | valid %s\n",
                    compressionCount, CPR_TARGET_COMPRESSIONS, compressionPeakMM,
                    compressionRateCPM, validCompression ? "YES" : "NO");

      compressionRecoilSeen = (tofDepthMM < CPR_RELEASE_DEPTH_MM);
      pendingRecoilStudent = (validCompression && !compressionRecoilSeen) ? activeStudent : 0;
      compressionArmed = true;
      finishCompression();

      if (compressionCount >= CPR_TARGET_COMPRESSIONS && !ventilationPhase) {
        ventilationPhase = true;
        breathCount = 0;
        lastCountedCompressionMs = 0;
        lastBreathPromptMs = 0;
        drawBreathScreen();
        // The 30-compression voice prompt is queued by the priority audio scheduler.
        Serial.println("30-COUNT COMPLETE - entering ventilation phase");
        lastBreathPromptMs = 0;
        lastBreathMissPromptMs = 0;
      }
    }

    tofPreviousDistanceMM = (float)distanceMM;
    tofPreviousDistanceReady = true;

  } else {
    tofValid = false;
    tofInvalidCount++;
    lastToFRangeStatus = measure.RangeStatus;

    Serial.print("TOF INVALID | RangeStatus: ");
    Serial.print(measure.RangeStatus);
    Serial.print(" | Reported distance: ");
    Serial.print(measure.RangeMilliMeter);
    Serial.print(" mm | Invalid count: ");
    Serial.println(tofInvalidCount);
  }
}

// ================================================
// CPR COMPRESSION / RATE / 30:2 STATE MACHINE
// ================================================

void playCPRTrack(int track, const char *label) {
  if (audioReady) {
    if (awaitingSwitch) return;
    dfPlayer.playMp3Folder(track);
    Serial.print("CPR AUDIO: ");
    Serial.println(label);
  } else {
    Serial.print("CPR AUDIO SKIPPED (DFPlayer unavailable): ");
    Serial.println(label);
  }
}

// Each completed compression is evaluated using its PEAK depth.
void finishCompression() {
  StudentStats* st = currentStats();
  if (st && compressionPeakMM >= CPR_COUNT_DEPTH_MM) {
    st->compressionTotal++;
    if (positionHasSample) {
      float sum=0, sx=0, sy=0;
      for (int i=0;i<9;i++) {
        sum += positionPeaks[i];
        sx += positionPeaks[i] * (i/3-1);
        sy += positionPeaks[i] * (1-i%3);
      }
      if (sum > 0) {
        st->positionMeasuredCount++;
        float x=sx/sum, y=sy/sum;
        if (x*x+y*y <= 0.25f && positionPeaks[4]/sum >= 0.10f) st->goodPositionCount++;
      }
    }
    st->depthPeakSumMM += compressionPeakMM;
    if (compressionPeakMM >= CPR_GOOD_DEPTH_MIN_MM && compressionPeakMM <= CPR_GOOD_DEPTH_MAX_MM) st->goodDepthTotal++;
    if (compressionRecoilSeen) st->fullRecoilTotal++;
    if (st->depthPeaksMM.length()) st->depthPeaksMM += ",";
    st->depthPeaksMM += String(compressionPeakMM, 1);
  }
  compressionPeakMM = 0;
  compressionRecoilSeen = false;
}

void processCompression() {
  if (!tofReady || !tofValid || ventilationPhase || !dashboardActive ||
      activeStudent == 0 || awaitingSwitch) return;

  if (tofDepthMM < CPR_FEEDBACK_DEPTH_MIN_MM) depthFeedback = "PRESS HARDER";
  else if (tofDepthMM <= CPR_FEEDBACK_DEPTH_MAX_MM) depthFeedback = "GOOD DEPTH";
  else depthFeedback = "PRESS LIGHTER";

  unsigned long now = millis();
  if (!compressionArmed) {
    if (tofDepthMM > compressionPeakMM) compressionPeakMM = tofDepthMM;
    return;
  }

  // Start tracking once depth reaches the detection threshold. The 13 mm
  // release threshold and 15 mm detection threshold provide hysteresis.
  if (tofDepthMM < CPR_DETECT_DEPTH_MM) return;
  if (lastCompressionAt != 0 && now - lastCompressionAt < CPR_MIN_INTERVAL_MS) return;

  compressionArmed = false;
  currentCompressionStartMs = now;
  compressionPeakMM = tofDepthMM;
  compressionRecoilSeen = false;
  for (int i=0;i<9;i++) positionPeaks[i]=0;
  positionHasSample=false;
  if (positionLastStudent == activeStudent && millis()-positionLastADC <= ADC_INTERVAL+100UL) capturePositionSample();

  // Measure cadence between ALL detected compression starts. Do not wait for
  // depth validation: shallow attempts must not make the next valid interval
  // span two or more physical compressions.
  if (lastCompressionAt != 0) {
    unsigned long intervalMs = now - lastCompressionAt;

    if (intervalMs <= 5000UL) {
      StudentStats* st = currentStats();
      if (st) { st->rateIntervals++; st->rateIntervalSumMs += intervalMs; }
      compressionIntervals[intervalIndex] = intervalMs;
      intervalIndex = (intervalIndex + 1) % 3;
      if (intervalCount < 3) intervalCount++;

      unsigned long intervalSumMs = 0;
      for (uint8_t i = 0; i < intervalCount; i++) {
        intervalSumMs += compressionIntervals[i];
      }
      if (intervalSumMs > 0) {
        compressionRateCPM = 60000.0f * intervalCount / intervalSumMs;
      }
    } else {
      // A pause longer than 5 seconds starts a fresh cadence measurement.
      intervalIndex = 0;
      intervalCount = 0;
      compressionRateCPM = 0.0f;
      compressionIntervals[0] = compressionIntervals[1] = compressionIntervals[2] = 0;
    }
  }
  lastCompressionAt = now;

  Serial.printf("COMPRESSION START | depth %.1f mm | rate %.1f cpm\n",
                tofDepthMM, compressionRateCPM);
  if (compressionCount >= CPR_TARGET_COMPRESSIONS) {
    // Finalize this compression on its release, before entering breath phase.
    // Ventilation begins after release to preserve the last peak.
    rateFeedback = "GIVE 2 BREATHS";
  }
}

void processBreathDetection() {
  if (!ventilationPhase || !sdpReady || !sdpDataValid) return;

  // Count a breath once when differential pressure reaches -0.1 Pa.
  // Re-arm only after pressure rises above -0.05 Pa.
  if (sdpPressurePa <= BREATH_AUDIO_THRESHOLD_PA && !breathAudioTriggered) {
    breathAudioTriggered = true;
    breathCount++;
    StudentStats* st = currentStats();
    if (st) st->breathTotal++;

    if (breathCount == 1) {
      playPriorityPrompt(BREATH_1_DETECTED_TRACK, "first breath detected");
      audioProtectedUntilMs = millis() + 3500UL;
      lastBreathPromptMs = millis();
      lastBreathMissPromptMs = 0;
    } else if (breathCount == 2) {
      playPriorityPrompt(BREATH_2_DETECTED_TRACK, "second breath detected");
      audioProtectedUntilMs = millis() + 3500UL;
      // Track 0015 follows after the second-breath announcement (non-blocking).
      pendingBreathsCompleteAt = millis() + 3500UL;
      ventilationPhase = false;
      compressionCount = 0;
      breathCount = 0;
      compressionArmed = true;
      lastCompressionAt = 0;
  currentCompressionStartMs = 0;
      lastCountedCompressionMs = 0;
      intervalIndex = 0;
      intervalCount = 0;
      compressionRateCPM = 0.0f;
      compressionIntervals[0] = compressionIntervals[1] = compressionIntervals[2] = 0;
      depthFeedback = "START COMPRESSIONS";
      rateFeedback = "MEASURING";
      Serial.println("2 BREATHS COMPLETE: COMPRESSION COUNT RESET TO 0");
    }
  }

  if (sdpPressurePa > BREATH_AUDIO_RESET_PA) {
    breathAudioTriggered = false;
  }
}

// ================================================
// 13. READ SDP810 DIFFERENTIAL PRESSURE
// ================================================

// Sensirion SDP8xx CRC-8: polynomial 0x31, initial value 0xFF.
uint8_t sdpCRC8(const uint8_t *data, uint8_t length) {
  uint8_t crc = 0xFF;

  for (uint8_t i = 0; i < length; i++) {
    crc ^= data[i];

    for (uint8_t bit = 0; bit < 8; bit++) {
      if (crc & 0x80) {
        crc = (crc << 1) ^ 0x31;
      } else {
        crc <<= 1;
      }
    }
  }

  return crc;
}

bool sendSDP810Command(uint16_t command) {
  Wire.beginTransmission(SDP810_ADDR);
  Wire.write((uint8_t)(command >> 8));
  Wire.write((uint8_t)(command & 0xFF));
  return Wire.endTransmission() == 0;
}

void startSDP810ContinuousMeasurement() {
  // Match the standalone working sketch:
  // stop any previous continuous measurement, then start SDP810 measurement.
  if (!sendSDP810Command(0x3FF9)) {
    sdpReady = false;
    Serial.println("SDP810 STOP COMMAND FAILED");
    return;
  }
  delay(10);

  if (!sendSDP810Command(0x3615)) {
    sdpReady = false;
    Serial.println("SDP810 MEASUREMENT START FAILED");
    return;
  }

  delay(50);
  sdpReady = true;
  Serial.println("SDP810 MEASUREMENT STARTED (0x3615)");
}

void readSDP810() {
  if (!sdpReady) return;

  const uint8_t bytesToRead = 9;
  uint8_t received = Wire.requestFrom((uint8_t)SDP810_ADDR, bytesToRead);

  if (received != bytesToRead) {
    sdpDataValid = false;
    while (Wire.available()) Wire.read();
    Serial.print("SDP810 READ ERROR, bytes received: ");
    Serial.println(received);
    return;
  }

  uint8_t data[9];
  for (uint8_t i = 0; i < bytesToRead; i++) {
    data[i] = Wire.read();
  }

  // Each 16-bit measurement is followed by its own CRC byte.
  if (sdpCRC8(&data[0], 2) != data[2] ||
      sdpCRC8(&data[3], 2) != data[5] ||
      sdpCRC8(&data[6], 2) != data[8]) {
    sdpDataValid = false;
    Serial.println("SDP810 CRC ERROR");
    return;
  }

  sdpPressureRaw = (int16_t)(((uint16_t)data[0] << 8) | data[1]);
  sdpTemperatureRaw = (int16_t)(((uint16_t)data[3] << 8) | data[4]);

  // Match standalone sketch: read scale factor from the third data word.
  uint16_t scaleFactor =
      ((uint16_t)data[6] << 8) | data[7];

  if (scaleFactor == 0) {
    sdpDataValid = false;
    Serial.println("SDP810 INVALID SCALE FACTOR");
    return;
  }

  sdpPressurePa = (float)sdpPressureRaw / (float)scaleFactor;
  sdpTemperatureC = (float)sdpTemperatureRaw / 200.0f;
  sdpDataValid = true;

  if (millis() - lastSDPLog >= SENSOR_LOG_INTERVAL) {
    lastSDPLog = millis();
    Serial.print("SDP810 | RAW: ");
    Serial.print(sdpPressureRaw);
    Serial.print(" | Differential Pressure: ");
    Serial.print(sdpPressurePa, 2);
    Serial.print(" Pa | Temperature: ");
    Serial.print(sdpTemperatureC, 2);
    Serial.println(" C");
  }

  // Breath counting is handled by the CPR 30:2 state machine.
  processBreathDetection();
}

// ================================================
// 14. READ RFID
// ================================================

void readRFID() {

  if (!rfidReady) return;

  // LCD and MFRC522 share the SPI bus.
  // Keep the LCD deselected while polling the RFID reader.
  digitalWrite(TFT_CS, HIGH);
  digitalWrite(RFID_SS, HIGH);

  if (!rfid.PICC_IsNewCardPresent()) return;

  if (!rfid.PICC_ReadCardSerial()) return;

  lastUID = "";

  for (byte i = 0; i < rfid.uid.size; i++) {

    if (rfid.uid.uidByte[i] < 0x10) {
      lastUID += "0";
    }

    lastUID += String(
      rfid.uid.uidByte[i],
      HEX
    );

    if (i < rfid.uid.size - 1) {
      lastUID += " ";
    }
  }

  lastUID.toUpperCase();
  String normalizedUID = lastUID;
  normalizedUID.replace(" ", "");
  if (dashboardActive && (screenState == SCREEN_RFID || screenState == SCREEN_CPR || screenState == SCREEN_BREATH)) {
    int scannedStudent = 0;
    if (normalizedUID == ST1_UID) scannedStudent = 1;
    else if (normalizedUID == ST2_UID) scannedStudent = 2;

    if (scannedStudent == 0) {
      Serial.println("UNKNOWN RFID: ignored");
      playPriorityPrompt(RFID_ERROR_TRACK, "unregistered RFID");
    } else {
      if (audioReady && !awaitingSwitch && activeStudent == 0) {
        const int studentVoiceTrack =
            (scannedStudent == 1) ? STUDENT1_IDENTIFIED_TRACK
                                  : STUDENT2_IDENTIFIED_TRACK;
        playPriorityPrompt(studentVoiceTrack,
                           scannedStudent == 1 ? "student 1 identified" : "student 2 identified");
      }
    }

    if (scannedStudent != 0 && awaitingSwitch) {
      if (scannedStudent != previousStudent) {
        unsigned long taggedAt = millis();
        switchGapLastMs = taggedAt - switchDueAt;
        switchGapTotalMs += switchGapLastMs;
        completedSwitches++;
        if (switchGapHistoryMs.length()) switchGapHistoryMs += ",";
        switchGapHistoryMs += String(switchGapLastMs);
        activeStudent = scannedStudent;
        awaitingSwitch = false;
        turnStartedAt = taggedAt;
        compressionArmed = true; compressionCount = 0; breathCount = 0;
        ventilationPhase = false; lastCompressionAt = 0; currentCompressionStartMs = 0; lastCountedCompressionMs = 0;
        compressionPeakMM = 0; compressionRecoilSeen = false;
        lastSwitchPromptMs = 0;
        playPriorityPrompt(SWITCH_COMPLETE_TRACK, "student switch complete");
        pendingNextStudentPromptAt = 0;
        pendingStudentIdentifiedTrack = (activeStudent == 1) ? STUDENT1_IDENTIFIED_TRACK : STUDENT2_IDENTIFIED_TRACK;
        pendingStudentIdentifiedAt = millis() + AUDIO_CLIP_GAP_MS;
        drawDashboard();
        Serial.println("SWITCH CONFIRMED: ST" + String(activeStudent));
        Serial.println("SWITCH GAP (ms): " + String(switchGapLastMs));
      } else {
        Serial.println("SCAN OTHER STUDENT TO RESUME");
      }
    } else if (scannedStudent != 0 && activeStudent == 0) {
      if (scannedStudent != 1) {
        Serial.println("ST1 RFID REQUIRED FIRST");
        rfid.PICC_HaltA();
        rfid.PCD_StopCrypto1();
        return;
      }
      pendingTrainingRFIDPromptAt = 0;
      if (adsReady && !positionBaselineSamples) readADC();
      activeStudent = scannedStudent;
      Serial.println("FIRST STUDENT: ST" + String(activeStudent));
      turnStartedAt = millis();
      pendingStudentIdentifiedTrack = START_CPR_TRACK;
      pendingStudentIdentifiedAt = millis() + AUDIO_CLIP_GAP_MS;
      // Student identification voice has just started; do not interrupt it
      // with another immediate DFPlayer.play() command.
      drawDashboard();
    } else if (scannedStudent != 0 && scannedStudent != activeStudent) {
      Serial.println("WAIT FOR THE 2-MINUTE SWITCH PROMPT");
    }
    Serial.println("RFID ROUTING -> ST" + String(activeStudent) +
                   " | ST1 FSR=" + String(st1Stats.fsrSamples) +
                   " | ST2 FSR=" + String(st2Stats.fsrSamples));
  }
  if (dashboardActive && sessionUIDs.indexOf(lastUID) < 0) {
    if (sessionUIDs.length()) sessionUIDs += ",";
    sessionUIDs += lastUID;
  }

  Serial.print("RFID UID: ");
  Serial.println(lastUID);

  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
}

// ================================================
// 15. UPDATE LCD DASHBOARD
// ================================================

String formatTurnTime(unsigned long milliseconds) {
  unsigned long sec = milliseconds / 1000UL;
  char b[8]; snprintf(b, sizeof(b), "%02lu:%02lu", sec/60UL, sec%60UL);
  return String(b);
}
void updateStudentTurnTimer() {
  if (!dashboardActive || screenState != SCREEN_CPR) return;
  unsigned long elapsed = 0;
  if (turnStartedAt && activeStudent != 0) elapsed = millis() - turnStartedAt;
  if (elapsed > TURN_DURATION_MS) elapsed = TURN_DURATION_MS;
  String value = formatTurnTime(elapsed);
  if (value != lastLCDTimeText) {
    tft.fillRect(18, 63, 204, 23, COLOR_CARD);
    drawCenteredText(value, 120, 65, 2, COLOR_CYAN);
    lastLCDTimeText = value;
  }
}

void updateLCD() {
  if (!dashboardActive || screenState != SCREEN_CPR) return;
  updateStudentTurnTimer();

  String countTofText = String(compressionCount) + "/" +
                        String(CPR_TARGET_COMPRESSIONS) + "  " +
                        (tofReady && tofValid
                         ? String((int)round(tofDepthMM)) + "mm"
                         : "--mm");
  if (countTofText != lastLCDCountText) {
    tft.fillRect(18, 113, 204, 27, COLOR_CARD);
    drawCenteredText(countTofText, 120, 116, 2, COLOR_CYAN);
    lastLCDCountText = countTofText;
  }

  String speedText = (compressionRateCPM > 0)
                       ? String((int)round(compressionRateCPM)) + " CPM"
                       : "-- CPM";
  if (speedText != lastLCDSpeedText) {
    tft.fillRect(18, 166, 204, 23, COLOR_CARD);
    drawCenteredText(speedText, 120, 168, 2, COLOR_CYAN);
    lastLCDSpeedText = speedText;
  }

  // Physical mannequin layout (top-to-bottom, left-to-right):
  // FSR1  FSR4  FSR7
  // FSR2  FSR5  FSR8
  // FSR3  FSR6  FSR9
  // NOTE: FSR1 and FSR7 positions are corrected (not reversed).
  const uint8_t physicalMap[9] = {0,3,6,1,4,7,2,5,8};
  const int cellX[3] = {18, 87, 156};
  const int cellY[3] = {220, 248, 276};

  for (int pos = 0; pos < 9; pos++) {
    int sensor = physicalMap[pos];
    if (fsrDisplayCache[sensor] == fsrRaw[sensor]) continue;

    int col = pos % 3;
    int row = pos / 3;
    int x = cellX[col];
    int y = cellY[row];

    bool calibrated = (FSR_THRESHOLD[sensor] > 0);
    bool detected = calibrated && (fsrRaw[sensor] >= FSR_THRESHOLD[sensor]);

    uint16_t fillColor = calibrated
      ? (detected ? COLOR_GREEN : COLOR_CARD)
      : COLOR_CARD;

    tft.fillRoundRect(x, y, 65, 24, 4, fillColor);
    tft.drawRoundRect(x, y, 65, 24, 4, COLOR_GRAY);

    tft.setTextSize(1);
    tft.setTextColor(COLOR_BLACK);
    tft.setCursor(x + 3, y + 8);
    tft.print("F");
    tft.print(sensor + 1);

    tft.setCursor(x + 22, y + 8);
    tft.print(fsrRaw[sensor]);

    fsrDisplayCache[sensor] = fsrRaw[sensor];
  }

  // Compact legend: green = threshold reached, gray = below threshold,
  // FSR1 remains neutral (threshold not assigned).
  tft.fillRect(18, 302, 204, 9, COLOR_CARD);
  tft.setTextSize(1);
  tft.setTextColor(COLOR_MUTED);
  tft.setCursor(20, 303); tft.print("GREEN: DETECT");
  tft.setCursor(105, 303); tft.print("F1: CAL");
}

// 16. START BUTTON
// ================================================

void checkStartButton() {
  bool reading=digitalRead(START_BUTTON);
  if (reading!=lastButtonReading) lastDebounceTime=millis();
  if (millis()-lastDebounceTime>debounceDelay && reading!=stableButtonState) {
    stableButtonState=reading;
    if (stableButtonState==LOW) {
      if (!dashboardActive) {
        resetSession();
        dashboardActive=true;
        screenState=SCREEN_RFID;
        drawRFIDScreen();
        playPriorityPrompt(TRAINING_START_TRACK, "training started");
        pendingTrainingRFIDPromptAt = millis() + AUDIO_CLIP_GAP_MS;
        Serial.println("START PRESSED - WAITING FOR ST1 RFID");
        lastADC=lastToF=lastRFID=lastLCD=lastSDP=millis();
      } else {
        if (activeStudent==1 && turnStartedAt) st1Stats.turnDurationMs=millis()-turnStartedAt;
        if (activeStudent==2 && turnStartedAt) st2Stats.turnDurationMs=millis()-turnStartedAt;
        dashboardActive=false;
        sessionDurationMs=millis()-sessionStartedAt;
        sessionFinished=true;
        drawStartScreen();
        Serial.println("SESSION FINISHED - BLE GET available");
        Serial.println(buildSessionJSON());
      }
    }
  }
  lastButtonReading=reading;
}

// ================================================
// 17. AUDIO SERIAL COMMANDS
// ================================================

void checkAudioCommand() {

  static String inputBuffer = "";

  while (Serial.available()) {

    char input = Serial.read();

    if (input == '\n' || input == '\r') {

      inputBuffer.trim();

      if (inputBuffer.length() > 0) {

        if (inputBuffer == "+") {

          audioVolume++;

          if (audioVolume > 30) {
            audioVolume = 30;
          }

          if (audioReady) {
            dfPlayer.volume(audioVolume);
          }

          Serial.print("Volume: ");
          Serial.println(audioVolume);

        } else if (inputBuffer == "-") {

          audioVolume--;

          if (audioVolume < 0) {
            audioVolume = 0;
          }

          if (audioReady) {
            dfPlayer.volume(audioVolume);
          }

          Serial.print("Volume: ");
          Serial.println(audioVolume);

        } else if (
          inputBuffer.equalsIgnoreCase("S")
        ) {

          if (audioReady) {
            dfPlayer.stop();
          }

          Serial.println("Audio stopped");

        } else {

          int track = inputBuffer.toInt();

          if (audioReady && track >= 1 && track <= 24) {

            dfPlayer.playMp3Folder(track);

            Serial.print("Playing track: ");
            Serial.println(track);
          }
        }

        inputBuffer = "";
      }

    } else if (
      (input >= '0' && input <= '9') ||
      input == '+' ||
      input == '-' ||
      input == 's' ||
      input == 'S'
    ) {

      if (inputBuffer.length() < 3) {

        inputBuffer += input;
      }
    }
  }
}

// ================================================
// 18. SETUP
// ================================================

void setup() {

  Serial.begin(115200);
  delay(500);

  Serial.println("\n================================");
  Serial.println("XI:ON SMART CPR");
  Serial.println("HARDWARE-FIRST INITIALIZATION");
  Serial.println("================================");

  // ------------------------------------------------
  // 1) Configure control pins BEFORE initializing any module.
  //    Keep both SPI devices deselected during startup.
  // ------------------------------------------------
  pinMode(START_BUTTON, INPUT_PULLUP);

  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);

  pinMode(TFT_CS, OUTPUT);
  pinMode(RFID_SS, OUTPUT);
  digitalWrite(TFT_CS, HIGH);
  digitalWrite(RFID_SS, HIGH);
  delay(20);

  // ------------------------------------------------
  // 2) Initialize shared SPI bus, then LCD first.
  //    Keep 4 MHz and rotation 3: the previously verified
  //    stable standalone LCD configuration.
  // ------------------------------------------------
  Serial.println("\n[LCD / SPI]");

  SPI.begin(TFT_SCK, 19, TFT_MOSI, TFT_CS);
  digitalWrite(RFID_SS, HIGH);
  digitalWrite(TFT_CS, HIGH);

  tft.init(240, 320);
  tft.setSPISpeed(4000000);
  tft.setRotation(0);
  tft.fillScreen(COLOR_BG);
  digitalWrite(RFID_SS, HIGH);
  drawStartScreen();

  Serial.println("LCD READY: 240x320 portrait, SPI 4MHz, rotation 0");

  // ------------------------------------------------
  // 3) Initialize I2C bus and I2C sensors.
  // ------------------------------------------------
  Serial.println("\n[I2C BUS]");
  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setClock(100000);
  Wire.setTimeOut(100);
  delay(50);

  // VL53L0X
  Serial.println("\n[TOF INITIALIZATION]");
  tofReady = tof.begin();
  if (tofReady) {
    Serial.println("VL53L0X READY");
    Serial.print("FIXED BASELINE: ");
    Serial.print(TOF_BASELINE_MM, 4);
    Serial.println(" mm");
  } else {
    Serial.println("VL53L0X INIT FAILED - check 3V3, GND, SDA and SCL.");
  }

  // ADS1115 x 3
  Serial.println("\n[ADS1115]");
  ads1Ready = ads1.begin(0x48, &Wire);
  ads2Ready = ads2.begin(0x49, &Wire);
  ads3Ready = ads3.begin(0x4A, &Wire);

  if (ads1Ready) { ads1.setGain(GAIN_ONE); ads1.setDataRate(RATE_ADS1115_860SPS); }
  if (ads2Ready) { ads2.setGain(GAIN_ONE); ads2.setDataRate(RATE_ADS1115_860SPS); }
  if (ads3Ready) { ads3.setGain(GAIN_ONE); ads3.setDataRate(RATE_ADS1115_860SPS); }

  adsReady = ads1Ready && ads2Ready && ads3Ready;
  Serial.print("ADS1 0x48: "); Serial.println(ads1Ready ? "READY" : "FAILED");
  Serial.print("ADS2 0x49: "); Serial.println(ads2Ready ? "READY" : "FAILED");
  Serial.print("ADS3 0x4A: "); Serial.println(ads3Ready ? "READY" : "FAILED");
  Serial.print("ALL ADS1115: "); Serial.println(adsReady ? "READY" : "PARTIAL / ERROR");

  // SDP810
  Serial.println("\n[SDP810]");
  Wire.beginTransmission(SDP810_ADDR);
  if (Wire.endTransmission() == 0) {
    Serial.println("SDP810 I2C ACK: OK");
    startSDP810ContinuousMeasurement();
  } else {
    sdpReady = false;
    Serial.println("SDP810 NOT FOUND");
  }

  // ------------------------------------------------
  // 4) Initialize RFID on the shared SPI bus.
  //    LCD CS must remain HIGH during RFID transactions.
  // ------------------------------------------------
  Serial.println("\n[RFID]");
  digitalWrite(TFT_CS, HIGH);
  digitalWrite(RFID_SS, HIGH);

  rfid.PCD_Init();
  delay(50);
  rfid.PCD_AntennaOn();
  rfid.PCD_SetAntennaGain(MFRC522::RxGain_max);
  delay(10);

  digitalWrite(RFID_SS, HIGH);
  digitalWrite(TFT_CS, HIGH);

  byte version = rfid.PCD_ReadRegister(MFRC522::VersionReg);
  if (version != 0x00 && version != 0xFF) {
    rfidReady = true;
    Serial.print("RFID READY: 0x");
    Serial.println(version, HEX);
  } else {
    rfidReady = false;
    Serial.println("RFID FAILED");
  }

  // ------------------------------------------------
  // 5) Initialize DFPlayer after display and sensors.
  // ------------------------------------------------
  Serial.println("\n[DFPLAYER]");
  dfSerial.begin(9600, SERIAL_8N1, DF_RX, DF_TX);
  if (dfPlayer.begin(dfSerial)) {
    audioReady = true;
    dfPlayer.volume(audioVolume);
    Serial.print("DFPLAYER READY | VOLUME: ");
    Serial.println(audioVolume);
  } else {
    audioReady = false;
    Serial.println("DFPLAYER FAILED");
  }

  // ------------------------------------------------
  // 6) Initialize BLE LAST, after hardware is ready.
  //    Redraw the LCD after BLE startup so the startup
  //    screen is the final operation on the display.
  // ------------------------------------------------
  Serial.println("\n[BLE]");
  initBLE();

  digitalWrite(RFID_SS, HIGH);
  digitalWrite(TFT_CS, HIGH);
  drawStartScreen();

  Serial.println("\n================================");
  Serial.println("INITIALIZATION COMPLETE");
  Serial.println("Press START button to open dashboard.");
  Serial.println("================================");
  playPriorityPrompt(PREPARE_TRAINING_TRACK, "prepare for training");

  Serial.println("Audio commands:");
  Serial.println("1-24 : Play final voice tracks");
  Serial.println("+    : Volume up");
  Serial.println("-    : Volume down");
  Serial.println("S    : Stop");
}

// ================================================
// 19. MAIN LOOP
// ================================================

void loop() {

  // Always check start button
  checkStartButton();
  if (sendRequested) {
    sendRequested = false;
    sendSessionBLE();
  }

  // Wait for start button
  if (!dashboardActive) {

    checkAudioCommand();

    return;
  }

  unsigned long now = millis();

  // Two-minute turn timer starts on the first recognized RFID scan.
  // At the limit, pause per-student accumulation until the OTHER tag is scanned.
  if (activeStudent != 0 && !awaitingSwitch &&
      now - turnStartedAt >= TURN_DURATION_MS) {
    if (!compressionArmed) finishCompression();
    if (activeStudent == 2) {
      // ST2 completes the final two-minute turn. Save duration and preserve BLE data.
      st2Stats.turnDurationMs = now - turnStartedAt;
      activeStudent = 0;
      awaitingSwitch = false;
      dashboardActive = false;
      sessionDurationMs = millis() - sessionStartedAt;
      sessionFinished = true;
      playPriorityPrompt(FINISH_VOICE_TRACK, "0019: session complete");
      drawStartScreen();
      Serial.println("ST2 FINISHED - SESSION COMPLETE - BLE GET AVAILABLE");
      Serial.println(buildSessionJSON());
      return;
    }
    // Save ST1's completed turn duration for the session report.
    st1Stats.turnDurationMs = now - turnStartedAt;

    compressionArmed = true; compressionCount = 0; breathCount = 0;
    ventilationPhase = false; lastCompressionAt = 0; currentCompressionStartMs = 0; lastCountedCompressionMs = 0;
    previousStudent = 1;
    switchDueAt = turnStartedAt + TURN_DURATION_MS;
    activeStudent = 0;
    awaitingSwitch = true;
    drawRFIDScreen();
    Serial.println("ST1 FINISHED - SCAN ST2 RFID");
    lastSwitchPromptMs = 0;
    servicePriorityPrompts();
  }

  // ToF first: prioritize compression timing over FSR scan and LCD redraw.
  now = millis();
  if (now - lastToF >= TOF_INTERVAL) {
    lastToF = now;
    readToF();
  }

  // FSR measurement
  now = millis();
  if (dashboardActive && now - lastADC >= ADC_INTERVAL) {
    lastADC = now;
    readADC();
  }

  // SDP810 differential pressure measurement
  now = millis();
  if (now - lastSDP >= SDP_INTERVAL) {

    lastSDP = now;

    readSDP810();
  }

  // RFID measurement
  now = millis();
  if (now - lastRFID >= RFID_INTERVAL) {

    lastRFID = now;

    readRFID();
  }

  // LCD update
  now = millis();
  if (now - lastLCD >= LCD_INTERVAL) {

    lastLCD = now;

    if (screenState == SCREEN_BREATH) {
      static int lastBreathCountShown = -1;
      static String lastBreathTimerShown = "";
      if (lastBreathCountShown != breathCount) {
        tft.fillRect(20, 105, 200, 38, COLOR_CARD);
        drawCenteredText(String(breathCount) + " / 2", 120, 111, 3, COLOR_RED);
        lastBreathCountShown = breathCount;
      }
      String breathTimer = "TIME " + formatTurnTime(turnStartedAt ? millis()-turnStartedAt : 0);
      if (breathTimer != lastBreathTimerShown) {
        tft.fillRect(18, 245, 204, 35, COLOR_CARD);
        drawCenteredText(breathTimer, 120, 253, 2, COLOR_CYAN);
        lastBreathTimerShown = breathTimer;
      }
    } else if (screenState == SCREEN_CPR) {
      updateLCD();
    }
  }

  // Highest-priority repeated guidance (no blocking delays).
  servicePriorityPrompts();
  // Audio commands
  checkAudioCommand();
}