/**
 * @file sketch.ino
 * @brief NutriPet FeedStation Node F1: local pet-food dispenser and portion controller.
 *
 * Built on the Modest IoT Nano Framework. The sketch only creates the Device instance;
 * every behavior is driven by sensor events handled in FeedStationDevice::on().
 *
 * @author <Last name, First name> (<student code>) - NutriPet developer team
 * @version 1.0
 */

#include <Arduino.h>
#include <memory>
#include <ModestIoT.h>

/** @name Company and developer information */
//@{
static const char* COMPANY_NAME                 = "NutriPet";
static const char* PRODUCT_NAME                 = "NutriPet FeedStation Node F1";
static const char* DEVELOPER_NAME               = "<Last name, First name>";
static const char* DEVELOPER_CODE               = "<student code>";
static const char* FIRMWARE_VERSION             = "NFS-F1 FW 1.0.0";
static const char* TELEMETRY_SCHEMA_VERSION     = "1.0";
//@}

/** @name GPIO pin assignments */
//@{
static const int WATER_TANK_TRIGGER_PIN         = 18;
static const int WATER_TANK_ECHO_PIN            = 19;
static const int PET_PROXIMITY_TRIGGER_PIN      = 23;
static const int PET_PROXIMITY_ECHO_PIN         = 34;
static const int LOAD_CELL_DATA_PIN             = 4;
static const int LOAD_CELL_CLOCK_PIN            = 5;
static const int DISPENSER_SERVO_PIN            = 13;
static const uint8_t LCD_I2C_ADDRESS            = 0x27;
//@}

/** @name Water tank configuration */
//@{
static const float TANK_HEIGHT_IN_CENTIMETERS           = 30.0f;
static const float TANK_FULL_DISTANCE_IN_CENTIMETERS    = 4.0f;
static const float TANK_CAPACITY_IN_MILLILITERS         = 2500.0f;
static const float TANK_EMPTY_THRESHOLD_IN_PERCENT      = 1.0f;
//@}

/** @name Food bowl configuration */
//@{
static const float LOAD_CELL_MINIMUM_WEIGHT_IN_GRAMS    = 0.0f;
static const float LOAD_CELL_MAXIMUM_WEIGHT_IN_GRAMS    = 5000.0f;
static const long  LOAD_CELL_MINIMUM_RAW_VALUE          = 0;
static const long  LOAD_CELL_MAXIMUM_RAW_VALUE          = 2100;
static const int   LOAD_CELL_FILTER_DEPTH               = 5;
static const float BOWL_NOMINAL_CAPACITY_IN_GRAMS       = 1000.0f;
static const float BOWL_RECOMMENDED_RATIO               = 0.80f;
static const float BOWL_MINIMUM_RATIO                   = 0.20f;
static const float BOWL_RECOMMENDED_WEIGHT_IN_GRAMS     = BOWL_NOMINAL_CAPACITY_IN_GRAMS * BOWL_RECOMMENDED_RATIO;
static const float BOWL_MINIMUM_WEIGHT_IN_GRAMS         = BOWL_NOMINAL_CAPACITY_IN_GRAMS * BOWL_MINIMUM_RATIO;
//@}

/** @name Pet proximity and servo configuration */
//@{
static const float PET_PROXIMITY_THRESHOLD_IN_CENTIMETERS = 20.0f;
static const int   SERVO_CLOSED_ANGLE_IN_DEGREES          = 0;
static const int   SERVO_OPEN_ANGLE_IN_DEGREES            = 90;
//@}

/** @name Display configuration */
//@{
static const int   LCD_COLUMNS                  = 16;
static const int   LCD_ROWS                     = 2;
static const int   LCD_LINE_BUFFER_SIZE         = LCD_COLUMNS + 1;
static const char* LCD_TANK_FORMAT              = "Water: %3d%%";
static const char* LCD_TANK_EMPTY_TEXT          = "Water: Empty";
static const char* LCD_WEIGHT_FORMAT            = "Food: %.1f g";
//@}

/** @name Engine and timing configuration */
//@{
static const unsigned long SERIAL_BAUD_RATE                     = 115200;
static const unsigned long SAMPLING_INTERVAL_IN_MILLISECONDS    = 500;
static const unsigned long STATUS_REPORT_INTERVAL_IN_MILLISECONDS = 10000;
static const unsigned long MAIN_LOOP_DELAY_IN_MILLISECONDS      = 60000;
static const int           ASYNC_ENGINE_QUEUE_DEPTH             = 16;
static const int           TIMER_GROUP_INDEX                    = 0;
static const I2cBusConfiguration I2C_CONFIGURATION{-1, -1, 100000};
//@}

/**
 * @brief Operation modes of the FeedStation.
 */
enum class OperationMode {
    NORMAL,        ///< Waiting for a pet; the servo is closed.
    DISPENSING,    ///< The servo is open until the bowl reaches the recommended weight.
    EMPTY_LOCKED   ///< Water tank empty; dispensing is blocked until it is refilled.
};

/**
 * @brief Returns the text that represents an operation mode.
 * @param mode Operation mode.
 * @return Constant text of the mode.
 */
static const char* operationModeToText(const OperationMode mode) {
    switch (mode) {
        case OperationMode::DISPENSING:   return "DISPENSING";
        case OperationMode::EMPTY_LOCKED: return "EMPTY_LOCKED";
        default:                          return "NORMAL";
    }
}

/**
 * @brief Telemetry payload with the operation metrics of the FeedStation.
 */
class FeedStationTelemetryPackage : public TelemetryPackage {
private:
    const char* operationMode;
    float tankLevelInPercent;
    int32_t tankVolumeInMilliliters;
    bool tankEmpty;
    float foodWeightInGrams;
    bool petNearby;
    int32_t dispensingCycles;
    int32_t proximityEvents;
    int32_t modeTransitions;

public:
    FeedStationTelemetryPackage(const char* mode, const float tankLevel, const int32_t tankVolume, const bool isTankEmpty,
                                const float foodWeight, const bool isPetNearby, const int32_t cycles,
                                const int32_t proximityCount, const int32_t transitions)
        : operationMode(mode),
          tankLevelInPercent(tankLevel),
          tankVolumeInMilliliters(tankVolume),
          tankEmpty(isTankEmpty),
          foodWeightInGrams(foodWeight),
          petNearby(isPetNearby),
          dispensingCycles(cycles),
          proximityEvents(proximityCount),
          modeTransitions(transitions) {
        schemaVersionValue = String(TELEMETRY_SCHEMA_VERSION);
    }

    ~FeedStationTelemetryPackage() override = default;

    /**
     * @brief Writes the metrics of the device into the telemetry JSON.
     * @param writer Telemetry writer that receives the fields.
     */
    void write(TelemetryWriter& writer) const override {
        writer.field("operationMode", operationMode);
        writer.field("tankLevelPercent", tankLevelInPercent);
        writer.field("tankVolumeMl", tankVolumeInMilliliters);
        writer.field("tankEmpty", tankEmpty);
        writer.field("foodWeightGrams", foodWeightInGrams);
        writer.field("petNearby", petNearby);
        writer.field("dispensingCycles", dispensingCycles);
        writer.field("proximityEvents", proximityEvents);
        writer.field("modeTransitions", modeTransitions);
    }
};

/**
 * @brief Mediator of the NutriPet FeedStation Node F1.
 *
 * Coordinates the water tank sensor, the pet proximity sensor, the load cell, the dispenser
 * servo and the LCD, and records the operation metrics as telemetry.
 */
class FeedStationDevice : public Device {
public:
    ~FeedStationDevice() override { stopAsynchronousEngine(); }

private:
    ArduinoI2cBus i2cBus;
    UltrasonicSensor waterTankSensor;
    UltrasonicSensor petProximitySensor;
    LoadCellAmplifier foodBowlScale;
    ServoMotor dispenserServo;
    CharacterLcdDisplay statusDisplay;

    OperationMode currentMode;
    float tankLevelInPercent;
    bool tankEmpty;
    float foodWeightInGrams;
    bool petNearby;
    bool hasTankReading;
    bool hasWeightReading;
    int32_t dispensingCycles;
    int32_t proximityEvents;
    int32_t modeTransitions;
    unsigned long lastStatusReportInMilliseconds;

    /**
     * @brief Converts the tank distance measured by the sensor into a fill percentage.
     * @param distanceInCentimeters Distance from the sensor to the water surface.
     * @return Fill level between 0 and 100 percent.
     */
    static float calculateTankLevelInPercent(const float distanceInCentimeters) {
        const float usableHeight = TANK_HEIGHT_IN_CENTIMETERS - TANK_FULL_DISTANCE_IN_CENTIMETERS;
        const float level = (TANK_HEIGHT_IN_CENTIMETERS - distanceInCentimeters) / usableHeight * 100.0f;
        return constrain(level, 0.0f, 100.0f);
    }

    /**
     * @brief Creates and enqueues a telemetry package with the current metrics.
     */
    void enqueueTelemetry() {
        const int32_t volume = static_cast<int32_t>(tankLevelInPercent / 100.0f * TANK_CAPACITY_IN_MILLILITERS);
        auto package = std::make_unique<FeedStationTelemetryPackage>(
            operationModeToText(currentMode), tankLevelInPercent, volume, tankEmpty,
            foodWeightInGrams, petNearby, dispensingCycles, proximityEvents, modeTransitions);
        enqueueTelemetryPayload(std::move(package));
    }

    /**
     * @brief Changes the operation mode, registers the transition and publishes telemetry.
     * @param newMode Mode to switch to.
     */
    void changeMode(const OperationMode newMode) {
        if (newMode == currentMode) {
            return;
        }
        Serial.printf("[Mode] %s -> %s\n", operationModeToText(currentMode), operationModeToText(newMode));
        currentMode = newMode;
        modeTransitions++;
        enqueueTelemetry();
    }

    /**
     * @brief Moves the dispenser servo to the requested angle.
     * @param angleInDegrees Target angle.
     */
    void moveServo(const int angleInDegrees) {
        dispenserServo.handle(Command{ServoMotor::DRIVE_TO_ANGLE_COMMAND_IDENTIFIER, angleInDegrees});
    }

    /**
     * @brief Shows the tank level and the food weight on the LCD.
     */
    void updateDisplay() {
        char tankLine[LCD_LINE_BUFFER_SIZE];
        char weightLine[LCD_LINE_BUFFER_SIZE];
        if (tankEmpty) {
            snprintf(tankLine, sizeof(tankLine), "%s", LCD_TANK_EMPTY_TEXT);
        } else {
            snprintf(tankLine, sizeof(tankLine), LCD_TANK_FORMAT, static_cast<int>(tankLevelInPercent));
        }
        snprintf(weightLine, sizeof(weightLine), LCD_WEIGHT_FORMAT, foodWeightInGrams);
        statusDisplay.setLineBuffer(0, tankLine);
        statusDisplay.setLineBuffer(1, weightLine);
        statusDisplay.handle(CharacterLcdDisplay::UPDATE_TEXT_COMMAND);
    }

    /**
     * @brief Applies the dispensing rules to the latest sensor readings.
     */
    void evaluateOperationRules() {
        if (tankEmpty) {
            if (currentMode != OperationMode::EMPTY_LOCKED) {
                moveServo(SERVO_CLOSED_ANGLE_IN_DEGREES);
                changeMode(OperationMode::EMPTY_LOCKED);
            }
            return;
        }
        if (currentMode == OperationMode::EMPTY_LOCKED) {
            changeMode(OperationMode::NORMAL);
        }
        if (currentMode == OperationMode::NORMAL && hasWeightReading &&
            foodWeightInGrams < BOWL_MINIMUM_WEIGHT_IN_GRAMS && petNearby) {
            moveServo(SERVO_OPEN_ANGLE_IN_DEGREES);
            changeMode(OperationMode::DISPENSING);
        } else if (currentMode == OperationMode::DISPENSING && foodWeightInGrams >= BOWL_RECOMMENDED_WEIGHT_IN_GRAMS) {
            moveServo(SERVO_CLOSED_ANGLE_IN_DEGREES);
            dispensingCycles++;
            changeMode(OperationMode::NORMAL);
        }
    }

    /**
     * @brief Publishes a periodic status package when the report interval elapsed.
     */
    void reportStatusIfDue() {
        const unsigned long now = millis();
        if (now - lastStatusReportInMilliseconds >= STATUS_REPORT_INTERVAL_IN_MILLISECONDS) {
            lastStatusReportInMilliseconds = now;
            enqueueTelemetry();
        }
    }

protected:
    /**
     * @brief Prints each queued telemetry package as JSON (no network gateway is required).
     * @param rawQueueItemPayload Package taken from the telemetry queue.
     * @runs_on{network}
     */
    void processQueuedTelemetryData(const TelemetryPackage* rawQueueItemPayload) const override {
        if (rawQueueItemPayload != nullptr) {
            Serial.printf("[Telemetry] %s\n", rawQueueItemPayload->toJsonString().c_str());
        }
    }

public:
    FeedStationDevice()
        : Device(SAMPLING_INTERVAL_IN_MILLISECONDS, TIMER_GROUP_INDEX),
          i2cBus(),
          waterTankSensor(WATER_TANK_TRIGGER_PIN, WATER_TANK_ECHO_PIN, this),
          petProximitySensor(PET_PROXIMITY_TRIGGER_PIN, PET_PROXIMITY_ECHO_PIN, this),
          foodBowlScale(LOAD_CELL_DATA_PIN, LOAD_CELL_CLOCK_PIN, LOAD_CELL_MINIMUM_WEIGHT_IN_GRAMS,
                        LOAD_CELL_MAXIMUM_WEIGHT_IN_GRAMS, LOAD_CELL_MINIMUM_RAW_VALUE,
                        LOAD_CELL_MAXIMUM_RAW_VALUE, LOAD_CELL_FILTER_DEPTH, this),
          dispenserServo(DISPENSER_SERVO_PIN, SERVO_CLOSED_ANGLE_IN_DEGREES, this),
          statusDisplay(i2cBus, LCD_I2C_ADDRESS, LCD_COLUMNS, LCD_ROWS, true, this),
          currentMode(OperationMode::NORMAL),
          tankLevelInPercent(0.0f),
          tankEmpty(false),
          foodWeightInGrams(0.0f),
          petNearby(false),
          hasTankReading(false),
          hasWeightReading(false),
          dispensingCycles(0),
          proximityEvents(0),
          modeTransitions(0),
          lastStatusReportInMilliseconds(0) {}

    /**
     * @brief Starts the I2C bus, the display, the sensor sampling and the asynchronous engine.
     * @return `true` when the device started correctly.
     */
    bool start() {
        if (i2cBus.start(I2C_CONFIGURATION) != I2cStatus::Ok || !statusDisplay.start()) {
            Serial.println("[FeedStation] I2C bus or LCD startup failed.");
            return false;
        }
        updateDisplay();

        if (!appendSensorToScheduler(&waterTankSensor, Sensor::MEASURE_DATA_REQUESTED_EVENT_IDENTIFIER) ||
            !appendSensorToScheduler(&petProximitySensor, Sensor::MEASURE_DATA_REQUESTED_EVENT_IDENTIFIER) ||
            !appendSensorToScheduler(&foodBowlScale, Sensor::MEASURE_DATA_REQUESTED_EVENT_IDENTIFIER)) {
            rollbackSensorRegistrations();
            Serial.println("[FeedStation] Sensor registration failed.");
            return false;
        }
        if (!initializeAsynchronousEngine(ASYNC_ENGINE_QUEUE_DEPTH)) {
            rollbackSensorRegistrations();
            return false;
        }
        return true;
    }

    /**
     * @brief Handles the events emitted by the sensors.
     * @param event Event received from a sensor.
     * @runs_on{sampler}
     */
    void on(Event event) override {
        if (event.identifier != Sensor::DATA_READ_EVENT_IDENTIFIER) {
            return;
        }
        if (event.sourceId == WATER_TANK_TRIGGER_PIN) {
            tankLevelInPercent = calculateTankLevelInPercent(waterTankSensor.getDistanceInCentimeters());
            tankEmpty = tankLevelInPercent <= TANK_EMPTY_THRESHOLD_IN_PERCENT;
            hasTankReading = true;
        } else if (event.sourceId == PET_PROXIMITY_TRIGGER_PIN) {
            const bool isPetNearby = petProximitySensor.getDistanceInCentimeters() <= PET_PROXIMITY_THRESHOLD_IN_CENTIMETERS;
            if (isPetNearby && !petNearby) {
                proximityEvents++;
                Serial.println("[Proximity] Pet detected.");
                petNearby = true;
                enqueueTelemetry();
            }
            petNearby = isPetNearby;
        } else if (event.sourceId == LOAD_CELL_DATA_PIN) {
            foodWeightInGrams = foodBowlScale.getWeightInGrams();
            hasWeightReading = true;
        }
        if (hasTankReading) {
            evaluateOperationRules();
        }
        updateDisplay();
        reportStatusIfDue();
    }
};

static FeedStationDevice* feedStationApplication = nullptr;

void setup() {
    Serial.begin(SERIAL_BAUD_RATE);
    Serial.printf("%s - %s\n", COMPANY_NAME, PRODUCT_NAME);
    Serial.printf("Developer: %s (%s)\n", DEVELOPER_NAME, DEVELOPER_CODE);
    Device::setFirmwareVersion(FIRMWARE_VERSION);
    feedStationApplication = new FeedStationDevice();
    if (!feedStationApplication->start()) {
        Serial.println("[FeedStation] Startup failed; the device was not started.");
    }
}

void loop() {
    // The framework handles sampling, rules and telemetry asynchronously; the loop only yields.
    vTaskDelay(pdMS_TO_TICKS(MAIN_LOOP_DELAY_IN_MILLISECONDS));
}
