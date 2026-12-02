#include <SPI.h>
#include <MFRC522.h>
#include <Servo.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <Keypad.h>

constexpr uint8_t RFID_SS = 53;
constexpr uint8_t RFID_RST = 49;
constexpr uint8_t SERVO_PIN = 9;
constexpr uint8_t BUZZER = 8;
constexpr uint8_t LED_R = 5;
constexpr uint8_t LED_G = 6;
constexpr uint8_t LED_B = 7;
constexpr uint8_t LCD_ADDRESS = 0x27;

//startes på horizontal
//40 er locked
//0 er unlocked

constexpr uint8_t LOCKED_ANGLE = 40;
constexpr uint8_t UNLOCKED_ANGLE = 0;
constexpr unsigned long RESULT_DURATION_MS = 1500;
constexpr unsigned long ANSWER_TIMEOUT_MS = 20000;
constexpr byte MAX_ANSWER_LENGTH = 4;

constexpr unsigned long COMET_PERIOD_MS = 2400;
constexpr int LINE_PIXELS = 80;
constexpr int HEAD_WIDTH = 4;
constexpr int TAIL_LENGTH = 10;
constexpr uint8_t COMET_SLOTS = 4;
constexpr unsigned long TYPE_CHAR_MS = 70;
constexpr unsigned long MESSAGE_HOLD_MS = 2500;
constexpr unsigned long CURSOR_BLINK_MS = 400;
constexpr unsigned long BREATH_PERIOD_MS = 2400;

constexpr uint8_t CHAR_LOCKED = 5;
constexpr uint8_t CHAR_UNLOCKED = 6;
constexpr uint8_t CHAR_BLOCK = 0xFF;
constexpr uint8_t ICON_COLUMN = 15;
constexpr uint8_t TEXT_AREA_WIDTH = 14;

const String AUTHORIZED[] = {
  "FBC53725",
};

constexpr byte ROWS = 4;
constexpr byte COLS = 4;

char KEYS[ROWS][COLS] = {
  {'1', '2', '3', 'A'},
  {'4', '5', '6', 'B'},
  {'7', '8', '9', 'C'},
  {'*', '0', '#', 'D'},
};

byte ROW_PINS[ROWS] = {30, 31, 32, 33};
byte COL_PINS[COLS] = {34, 35, 36, 37};

//AI ER BENYTTET TIL LOCKED IKON
byte LOCKED_ICON[8] = {
  0b01110,
  0b10001,
  0b10001,
  0b11111,
  0b11011,
  0b11011,
  0b11111,
  0b00000,
};

byte UNLOCKED_ICON[8] = {
  0b01110,
  0b10000,
  0b10000,
  0b11111,
  0b11011,
  0b11011,
  0b11111,
  0b00000,
};

enum class AnswerResult { Correct, Wrong, Timeout };

struct MathProblem {
  String text;
  int answer;
};

struct IdleState {
  byte message;
  byte typed;
  unsigned long lastStep;
  bool holding;
  bool cursorOn;
  int cometFirst;
  int cometLast;
  int cometHead;
  int cometDir;
};

MFRC522 rfid(RFID_SS, RFID_RST);
Servo lock;
LiquidCrystal_I2C lcd(LCD_ADDRESS, 16, 2);
Keypad keypad = Keypad(makeKeymap(KEYS), ROW_PINS, COL_PINS, ROWS, COLS);
bool unlocked = false;
IdleState idle;

void writeScreen(const String &top, const String &bottom) {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(top);
  lcd.setCursor(0, 1);
  lcd.print(bottom);
}

void setColor(uint8_t r, uint8_t g, uint8_t b) {
  analogWrite(LED_R, r);
  analogWrite(LED_G, g);
  analogWrite(LED_B, b);
}

String lockStatus() {
  return unlocked ? "Skab oplaast" : "Skab laast";
}

String idleMessage(byte index) {
  return index == 0 ? "Scan dit kort" : lockStatus();
}

void startIdle() {
  setColor(0, 0, 0);
  lcd.clear();
  lcd.setCursor(ICON_COLUMN, 0);
  lcd.write(unlocked ? CHAR_UNLOCKED : CHAR_LOCKED);
  idle = {0, 0, millis(), false, false, 0, -1, -1, 0};
}

void showIdle() {
  startIdle();
}

void nextIdleMessage(unsigned long now) {
  lcd.setCursor(0, 0);
  for (byte i = 0; i < TEXT_AREA_WIDTH; i++) lcd.print(' ');
  idle.message = (idle.message + 1) % 2;
  idle.typed = 0;
  idle.holding = false;
  idle.cursorOn = false;
  idle.lastStep = now;
}

void updateTypewriter(unsigned long now) {
  String message = idleMessage(idle.message);

  if (!idle.holding) {
    if (now - idle.lastStep < TYPE_CHAR_MS) return;
    idle.lastStep = now;

    if (idle.typed < message.length()) {
      lcd.setCursor(idle.typed, 0);
      lcd.print(message[idle.typed]);
      lcd.write(CHAR_BLOCK);
      idle.typed++;
      idle.cursorOn = true;
    } else {
      idle.holding = true;
    }
    return;
  }

  if (now - idle.lastStep >= MESSAGE_HOLD_MS) {
    nextIdleMessage(now);
    return;
  }

  bool cursorOn = ((now - idle.lastStep) / CURSOR_BLINK_MS) % 2 == 1;
  if (cursorOn == idle.cursorOn) return;

  idle.cursorOn = cursorOn;
  lcd.setCursor(idle.typed, 0);
  lcd.write(cursorOn ? CHAR_BLOCK : ' ');
}

bool cometPixel(int x, byte row, int head, int dir) {
  if (row == 0 || row == 7) return false;
  if (x >= head && x < head + HEAD_WIDTH) return true;

  int distance = dir > 0 ? head - x : x - (head + HEAD_WIDTH - 1);
  if (distance < 1 || distance > TAIL_LENGTH) return false;
  if (distance <= 3) return (row + x) % 4 != 0;
  if (distance <= 6) return (row + x) % 2 == 0;
  return (row + x) % 4 == 0;
}

void drawCometCell(int cell, int head, int dir) {
  byte pattern[8];
  for (byte row = 0; row < 8; row++) {
    pattern[row] = 0;
    for (byte column = 0; column < 5; column++) {
      if (cometPixel(cell * 5 + column, row, head, dir)) pattern[row] |= 0b10000 >> column;
    }
  }

  uint8_t slot = cell % COMET_SLOTS;
  lcd.createChar(slot, pattern);
  lcd.setCursor(cell, 1);
  lcd.write(slot);
}

void updateComet(unsigned long now) {
  float t = (now % COMET_PERIOD_MS) / float(COMET_PERIOD_MS);
  int maxHead = LINE_PIXELS - HEAD_WIDTH;
  int head = round((1 - cos(TWO_PI * t)) / 2 * maxHead);
  int dir = t < 0.5 ? 1 : -1;
  if (head == idle.cometHead && dir == idle.cometDir) return;

  int minX = dir > 0 ? head - TAIL_LENGTH : head;
  int maxX = dir > 0 ? head + HEAD_WIDTH - 1 : head + HEAD_WIDTH - 1 + TAIL_LENGTH;
  int first = max(minX, 0) / 5;
  int last = min(maxX, LINE_PIXELS - 1) / 5;

  for (int cell = idle.cometFirst; cell <= idle.cometLast; cell++) {
    if (cell >= first && cell <= last) continue;
    lcd.setCursor(cell, 1);
    lcd.write(' ');
  }

  for (int cell = first; cell <= last; cell++) drawCometCell(cell, head, dir);

  idle.cometFirst = first;
  idle.cometLast = last;
  idle.cometHead = head;
  idle.cometDir = dir;
}

void updateBreathing(unsigned long now) {
  unsigned long half = BREATH_PERIOD_MS / 2;
  unsigned long t = now % BREATH_PERIOD_MS;
  unsigned long level = t < half ? t * 255 / half : (BREATH_PERIOD_MS - t) * 255 / half;
  setColor(0, 0, level * level / 255);
}

void updateIdleAnimation() {
  unsigned long now = millis();
  updateTypewriter(now);
  updateComet(now);
  updateBreathing(now);
}

void setLock(bool shouldUnlock) {
  unlocked = shouldUnlock;
  lock.write(unlocked ? UNLOCKED_ANGLE : LOCKED_ANGLE);
  Serial.println(lockStatus());
}

void signalSuccess() {
  setColor(0, 255, 0);
  tone(BUZZER, 1500, 120);
  delay(150);
  tone(BUZZER, 2000, 150);
}

void signalError() {
  setColor(255, 0, 0);
  tone(BUZZER, 300, 500);
}

void signalKeyPress() {
  tone(BUZZER, 2500, 30);
}

String readUid() {
  String uid;
  for (byte i = 0; i < rfid.uid.size; i++) {
    if (rfid.uid.uidByte[i] < 0x10) uid += '0';
    uid += String(rfid.uid.uidByte[i], HEX);
  }
  uid.toUpperCase();
  return uid;
}

bool isAuthorized(const String &uid) {
  for (const String &allowed : AUTHORIZED) {
    if (uid == allowed) return true;
  }
  return false;
}

MathProblem createProblem() {
  int a;
  int b;
  switch (random(3)) {
    case 0:
      a = random(10, 50);
      b = random(1, 50);
      return {String(a) + " + " + String(b), a + b};
    case 1:
      a = random(10, 100);
      b = random(1, a);
      return {String(a) + " - " + String(b), a - b};
    default:
      a = random(2, 10);
      b = random(2, 10);
      return {String(a) + " x " + String(b), a * b};
  }
}

AnswerResult solveProblem() {
  MathProblem problem = createProblem();
  String question = problem.text + " = ?";
  String answer;
  unsigned long start = millis();

  Serial.print("Regnestykke: ");
  Serial.println(question);

  setColor(0, 0, 255);
  writeScreen(question, "#=OK  *=slet");

  while (millis() - start < ANSWER_TIMEOUT_MS) {
    char key = keypad.getKey();
    if (!key) continue;

    if (key == '#') {
      if (answer.length() == 0) continue;
      return answer.toInt() == problem.answer ? AnswerResult::Correct : AnswerResult::Wrong;
    }

    if (key == '*') {
      if (answer.length() > 0) answer.remove(answer.length() - 1);
    } else if (key >= '0' && key <= '9' && answer.length() < MAX_ANSWER_LENGTH) {
      answer += key;
    } else {
      continue;
    }

    signalKeyPress();
    writeScreen(question, "Svar: " + answer);
  }

  return AnswerResult::Timeout;
}

void handleUnlockAttempt() {
  switch (solveProblem()) {
    case AnswerResult::Correct:
      setLock(true);
      signalSuccess();
      writeScreen("Adgang godkendt", lockStatus());
      break;
    case AnswerResult::Wrong:
      signalError();
      writeScreen("Forkert svar", lockStatus());
      break;
    case AnswerResult::Timeout:
      signalError();
      writeScreen("Tiden er gaaet", lockStatus());
      break;
  }
}

void setup() {
  Serial.begin(9600);
  randomSeed(analogRead(A0));

  pinMode(BUZZER, OUTPUT);
  pinMode(LED_R, OUTPUT);
  pinMode(LED_G, OUTPUT);
  pinMode(LED_B, OUTPUT);

  lcd.init();
  lcd.backlight();
  lcd.createChar(CHAR_LOCKED, LOCKED_ICON);
  lcd.createChar(CHAR_UNLOCKED, UNLOCKED_ICON);
  writeScreen("Starter...", "");

  lock.attach(SERVO_PIN);
  lock.write(LOCKED_ANGLE);

  SPI.begin();
  rfid.PCD_Init();

  byte version = rfid.PCD_ReadRegister(MFRC522::VersionReg);
  if (version == 0x00 || version == 0xFF) {
    Serial.println("RC522 ikke fundet - tjek ledninger og spaendingsdeler");
    setColor(255, 0, 0);
    writeScreen("RFID fejl", "Tjek ledninger");
    while (true);
  }

  Serial.print("RC522 fundet, version 0x");
  Serial.println(version, HEX);
  showIdle();
}

void loop() {
  updateIdleAnimation();

  if (!rfid.PICC_IsNewCardPresent() || !rfid.PICC_ReadCardSerial()) return;

  String uid = readUid();
  bool authorized = isAuthorized(uid);

  Serial.print("UID: ");
  Serial.print(uid);
  Serial.println(authorized ? "  ->  Adgang godkendt" : "  ->  Adgang afvist");

  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();

  if (!authorized) {
    signalError();
    writeScreen("Adgang afvist", lockStatus());
  } else if (unlocked) {
    setLock(false);
    signalSuccess();
    writeScreen("Adgang godkendt", lockStatus());
  } else {
    handleUnlockAttempt();
  }

  delay(RESULT_DURATION_MS);
  showIdle();
}
