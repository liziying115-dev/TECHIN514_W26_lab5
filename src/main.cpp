#define ENABLE_USER_AUTH
#define ENABLE_DATABASE

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <FirebaseClient.h>
#include "config.h"  

// Configuration
#define TRIG_PIN 5
#define ECHO_PIN 4
#define SLEEP_INTERVAL 10      // Sleep for 10 seconds between measurements
#define MEASUREMENTS_PER_BATCH 3  // Collect 3 measurements before uploading (optimized)
#define WIFI_TIMEOUT 8000      // 8 second WiFi timeout

// RTC Memory (Persists Through Deep Sleep) 
RTC_DATA_ATTR float measurements[MEASUREMENTS_PER_BATCH];
RTC_DATA_ATTR int measurementCount = 0;
RTC_DATA_ATTR int totalCycles = 0;

// Firebase Configuration
UserAuth user_auth(FIREBASE_API_KEY, 
                   FIREBASE_USER_EMAIL, 
                   FIREBASE_USER_PASSWORD);

FirebaseApp app;
WiFiClientSecure ssl_client;
using AsyncClient = AsyncClientClass;
AsyncClient async_client(ssl_client);
RealtimeDatabase Database;
AsyncResult dbResult;

// Function Declarations 
float getDistance();
void uploadBatch();
void enterDeepSleep();
void processData(AsyncResult &aResult);

void setup() {
    Serial.begin(115200);
    delay(100);
    
    totalCycles++;
    
    Serial.println("\n========================================");
    Serial.print("Wake Cycle #");
    Serial.println(totalCycles);
    Serial.print("Measurement Count: ");
    Serial.println(measurementCount);
    Serial.println("========================================");
    
    // Check if it's time to upload
    if (measurementCount >= MEASUREMENTS_PER_BATCH) {
        Serial.println(" Batch full - uploading to Firebase...");
        uploadBatch();
        measurementCount = 0;  // Reset counter
    } else {
        // Just take a measurement and go back to sleep
        Serial.println(" Taking measurement...");
        pinMode(TRIG_PIN, OUTPUT);
        pinMode(ECHO_PIN, INPUT);
        
        measurements[measurementCount] = getDistance();
        
        Serial.print("Measurement #");
        Serial.print(measurementCount + 1);
        Serial.print(": ");
        Serial.print(measurements[measurementCount]);
        Serial.println(" cm");
        
        measurementCount++;
        
        Serial.print("Next upload in ");
        Serial.print((MEASUREMENTS_PER_BATCH - measurementCount) * SLEEP_INTERVAL);
        Serial.println(" seconds");
    }
    
    // Enter deep sleep
    enterDeepSleep();
}

void loop() {
    // Never reaches here - ESP32 goes to deep sleep
}

float getDistance() {
    digitalWrite(TRIG_PIN, LOW);
    delayMicroseconds(2);
    digitalWrite(TRIG_PIN, HIGH);
    delayMicroseconds(10);
    digitalWrite(TRIG_PIN, LOW);
    
    long duration = pulseIn(ECHO_PIN, HIGH, 30000);
    float distance = duration * 0.0343 / 2;
    
    if (distance < 2 || distance > 400) {
        distance = -1;
    }
    
    return distance;
}

void uploadBatch() {
    // Connect to WiFi
    Serial.println("\n Connecting to WiFi...");
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    WiFi.setSleep(false);  // Disable sleep for faster transmission
    
    unsigned long startAttempt = millis();
    int dots = 0;
    while (WiFi.status() != WL_CONNECTED && 
           millis() - startAttempt < WIFI_TIMEOUT) {
        delay(500);
        Serial.print(".");
        dots++;
        if (dots % 20 == 0) Serial.println();
    }
    
    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("\n WiFi connection failed - skipping upload");
        return;
    }
    
    Serial.println("\n WiFi connected!");
    Serial.print("   IP: ");
    Serial.println(WiFi.localIP());
    Serial.print("   RSSI: ");
    Serial.print(WiFi.RSSI());
    Serial.println(" dBm");
    
    // Initialize Firebase
    Serial.println("\n Connecting to Firebase...");
    ssl_client.setInsecure();
    ssl_client.setHandshakeTimeout(5);
    
    initializeApp(async_client, app, getAuth(user_auth), processData, "authTask");
    app.getApp<RealtimeDatabase>(Database);
    Database.url(FIREBASE_DATABASE_URL);
    
    // Wait for Firebase ready
    unsigned long fbStart = millis();
    while (!app.ready() && millis() - fbStart < 5000) {
        app.loop();
        delay(50);
    }
    
    if (app.ready()) {
        Serial.println(" Firebase connected!");
        Serial.println("\n Uploading batch...");
        
        // Upload all measurements in batch
        unsigned long batchTimestamp = millis();
        String batchPath = "/power_efficient_data/batch_" + String(totalCycles);
        
        for (int i = 0; i < MEASUREMENTS_PER_BATCH; i++) {
            String path = batchPath + "/measurement_" + String(i);
            
            // Upload distance
            Database.set<float>(async_client, path + "/distance", measurements[i], dbResult);
            app.loop();
            
            // Upload timestamp (estimated based on sleep intervals)
            unsigned long timestamp = batchTimestamp - ((MEASUREMENTS_PER_BATCH - i - 1) * SLEEP_INTERVAL * 1000);
            Database.set<unsigned long>(async_client, path + "/timestamp", timestamp, dbResult);
            app.loop();
            
            // Upload measurement index
            Database.set<int>(async_client, path + "/index", i, dbResult);
            app.loop();
            
            Serial.print("   [");
            Serial.print(i + 1);
            Serial.print("/");
            Serial.print(MEASUREMENTS_PER_BATCH);
            Serial.print("] ");
            Serial.print(measurements[i]);
            Serial.println(" cm");
            
            // Removed delay - upload as fast as possible
        }
        
        // Upload batch metadata
        Database.set<int>(async_client, batchPath + "/cycle_number", totalCycles, dbResult);
        Database.set<int>(async_client, batchPath + "/measurement_count", MEASUREMENTS_PER_BATCH, dbResult);
        Database.set<String>(async_client, batchPath + "/strategy", "deep_sleep_batch", dbResult);
        
        Serial.println("\n Batch upload complete!");
        
        delay(500);  // Brief delay to ensure transmission completes
    } else {
        Serial.println(" Firebase connection failed");
    }
    
    // Disconnect WiFi
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
    Serial.println("\n WiFi disconnected");
}

void enterDeepSleep() {
    Serial.print("\n Entering deep sleep for ");
    Serial.print(SLEEP_INTERVAL);
    Serial.println(" seconds...");
    Serial.println("========================================\n");
    Serial.flush();
    
    esp_sleep_enable_timer_wakeup(SLEEP_INTERVAL * 1000000ULL);
    esp_deep_sleep_start();
}

void processData(AsyncResult &aResult)
{
    if (!aResult.isResult())
        return;
        
    if (aResult.isError()) {
        Serial.print("Firebase Error: ");
        Serial.println(aResult.error().message().c_str());
    }
}