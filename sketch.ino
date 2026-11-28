#include <Arduino.h>
#include <DHT.h>
#include <ESP32Servo.h>

// Hardware pin connections
const int GAS_SENSOR_PIN = 34;
const int DHT_SENSOR_PIN = 4;
const int VIBRATION_PIN  = 27;
const int RELAY_PIN      = 26;
const int VENT_SERVO_PIN = 18;

DHT dht(DHT_SENSOR_PIN, DHT22);
Servo exhaustVent;

// Global variables shared between the two CPU cores
volatile int shakeCount = 0;
float currentTemp       = 25.0;
float currentHumidity   = 50.0;
int gasReading          = 0;
int machineHealth       = 100;
bool isShutDown         = false;

// Runs immediately whenever the vibration sensor detects a bump or shake
void IRAM_ATTR handleVibration() {
  shakeCount++;
}

// Core 1: Watches for danger and controls the relay and exhaust vent
void monitorSafety(void *parameter) {
  while (true) {
    gasReading = analogRead(GAS_SENSOR_PIN);

    // Deduct points from the 100% health score based on sensor readings
    int gasDrop  = constrain(map(gasReading, 1200, 4095, 0, 50), 0, 50);
    int tempDrop = (currentTemp > 40.0) ? (int)((currentTemp - 40.0) * 3) : 0;
    int vibDrop  = shakeCount * 15;

    machineHealth = constrain(100 - gasDrop - tempDrop - vibDrop, 0, 100);

    // Trigger an emergency stop if gas, heat, or shaking gets too high
    bool dangerDetected = (gasReading > 3700) || (currentTemp > 50.0) || (shakeCount >= 3);

    if (dangerDetected && !isShutDown) {
      isShutDown = true;
      digitalWrite(RELAY_PIN, LOW); // Cut power to the machine
      exhaustVent.write(90);        // Swing the exhaust vent open
      Serial.println("\nALERT: Unsafe levels detected! Power cut and exhaust vent opened.");
    } 
    // Bring the machine back online once conditions are safe again
    else if (!dangerDetected && machineHealth >= 80 && isShutDown) {
      isShutDown = false;
      digitalWrite(RELAY_PIN, HIGH); // Turn machine power back on
      exhaustVent.write(0);          // Close the exhaust vent
      Serial.println("\nINFO: Conditions are safe again. Machine power restored.");
    }

    // Slowly reduce the shake counter over time
    if (shakeCount > 0) {
      shakeCount--;
    }

    vTaskDelay(pdMS_TO_TICKS(500));
  }
}

// Core 0: Reads temperature/humidity and prints status updates
void logEnvironment(void *parameter) {
  while (true) {
    float temp = dht.readTemperature();
    float hum  = dht.readHumidity();

    if (!isnan(temp) && !isnan(hum)) {
      currentTemp     = temp;
      currentHumidity = hum;
    }

    Serial.printf("Health: %d%% | Temp: %.1f C | Humidity: %.1f%% | Gas: %d | State: %s\n",
                  machineHealth,
                  currentTemp,
                  currentHumidity,
                  gasReading,
                  isShutDown ? "SHUTDOWN" : "Running");

    vTaskDelay(pdMS_TO_TICKS(2000));
  }
}

void setup() {
  Serial.begin(115200);
  dht.begin();

  // Start with the machine powered on and the vent closed
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, HIGH);

  exhaustVent.attach(VENT_SERVO_PIN);
  exhaustVent.write(0);

  // Listen for sudden vibrations on pin 27
  pinMode(VIBRATION_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(VIBRATION_PIN), handleVibration, FALLING);

  Serial.println("Starting Machine Safety Monitor...");

  // Run safety checks on Core 1 and status logging on Core 0
  xTaskCreatePinnedToCore(monitorSafety,  "SafetyLoop", 4096, NULL, 2, NULL, 1);
  xTaskCreatePinnedToCore(logEnvironment, "StatusLog",  4096, NULL, 1, NULL, 0);
}

void loop() {
  // Everything runs inside the two background tasks above
  vTaskDelay(pdMS_TO_TICKS(1000));
}
