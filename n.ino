#include <WiFi.h>
#include <WebServer.h>
#include <TinyGPS++.h>
#include <XPowersLib.h> // Required for T-Beam v1.2 PMU
#include <Wire.h>

// --- WIFI CONFIGURATION ---
const char* ssid = "boardgpt";
const char* password = "123123123";

// --- T-BEAM V1.2 PIN DEFINITIONS ---
#define GPS_RX_PIN 34  // ESP32 RX (From GPS TX) - Pin 34 is INPUT ONLY
#define GPS_TX_PIN 12  // ESP32 TX (To GPS RX)
#define I2C_SDA 21
#define I2C_SCL 22

WebServer server(80);
TinyGPSPlus gps;
HardwareSerial SerialGPS(1); // Use UART 1
XPowersAXP2101 PMU;          // Specific chip for T-Beam v1.2

// --- DASHBOARD HTML (Zhailau Dashboard) ---
const char index_html[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html>
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0, maximum-scale=1.0, user-scalable=no">
    <title>Zhailau | Dashboard</title>
    <link href="https://fonts.googleapis.com/css2?family=Inter:wght@400;500;600;700&display=swap" rel="stylesheet">
    <link rel="stylesheet" href="https://unpkg.com/leaflet@1.9.4/dist/leaflet.css" />
    <script src="https://unpkg.com/leaflet@1.9.4/dist/leaflet.js"></script>
    <style>
        :root { --primary: #00965E; --bg: #f3f4f6; --text-main: #111827; --text-sub: #6B7280; --shadow: 0 10px 15px -3px rgba(0, 0, 0, 0.1); --radius: 16px; }
        body { margin: 0; height: 100vh; width: 100vw; overflow: hidden; font-family: 'Inter', sans-serif; background: var(--bg); }
        #map { position: absolute; top: 0; left: 0; width: 100%; height: 100%; z-index: 1; }
        .navbar { position: absolute; top: 20px; left: 20px; right: 20px; z-index: 100; background: rgba(255,255,255,0.95); backdrop-filter: blur(10px); padding: 12px 20px; border-radius: var(--radius); box-shadow: var(--shadow); display: flex; justify-content: space-between; align-items: center; }
        .brand { font-weight: 800; color: var(--primary); font-size: 20px; }
        .stats-card { position: absolute; top: 90px; left: 20px; z-index: 90; background: white; padding: 20px; border-radius: var(--radius); box-shadow: var(--shadow); width: 240px; }
        .stat-row { display: flex; justify-content: space-between; margin-bottom: 8px; font-size: 14px; }
        .stat-val { font-weight: 700; }
        .val-danger { color: #EF4444; }
    </style>
</head>
<body>
    <nav class="navbar"><div class="brand">Zhailau Dashboard</div></nav>
    <div class="stats-card">
        <div style="font-size: 11px; color: var(--text-sub); font-weight: 700; margin-bottom: 12px; text-transform:uppercase;">Live Hardware Feed</div>
        <div class="stat-row"><span>Satellites</span><span id="sat_val" class="stat-val">0</span></div>
        <div class="stat-row"><span>Latitude</span><span id="lat_val" class="stat-val">0.0</span></div>
        <div class="stat-row"><span>Longitude</span><span id="lng_val" class="stat-val">0.0</span></div>
        <div class="stat-row"><span>Status</span><span id="status_val" class="stat-val">Searching...</span></div>
    </div>
    <div id="map"></div>
    <script>
        var map = L.map('map', { zoomControl: false }).setView([48.0196, 66.9237], 5);
        L.tileLayer('https://{s}.basemaps.cartocdn.com/light_all/{z}/{x}/{y}{r}.png', { maxZoom: 20 }).addTo(map);
        var marker = L.circleMarker([0, 0], { radius: 10, fillColor: "#00965E", color: "white", weight: 3, fillOpacity: 1 }).addTo(map);

        function updateData() {
            fetch('/data').then(res => res.json()).then(data => {
                document.getElementById('sat_val').innerText = data.sats;
                document.getElementById('lat_val').innerText = data.lat.toFixed(5);
                document.getElementById('lng_val').innerText = data.lng.toFixed(5);
                
                if(data.lat !== 0 && data.lng !== 0) {
                    document.getElementById('status_val').innerText = "Signal Fixed";
                    document.getElementById('status_val').style.color = "#00965E";
                    var newPos = [data.lat, data.lng];
                    marker.setLatLng(newPos);
                    map.setView(newPos, 16);
                } else {
                    document.getElementById('status_val').innerText = "Waiting for Fix...";
                    document.getElementById('status_val').style.color = "#EF4444";
                }
            }).catch(e => console.log("ESP32 Connection Lost"));
        }
        setInterval(updateData, 2000);
    </script>
</body></html>
)rawliteral";

void setup() {
    Serial.begin(115200);

    // 1. Initialize Power Management (AXP2101)
    Wire.begin(I2C_SDA, I2C_SCL);
    if (!PMU.begin(Wire, AXP2101_SLAVE_ADDRESS, I2C_SDA, I2C_SCL)) {
        Serial.println("AXP2101 Not Found!");
    } else {
        // Power ON GPS (ALDO2 rail on T-Beam v1.2)
        PMU.setALDO2Voltage(3300); 
        PMU.enableALDO2(); 
        Serial.println("GPS Power Enabled via AXP2101");
    }

    // 2. Initialize GPS Serial
    // Correct Order: (Baud, Config, RX, TX) 
    // RX=34 (input from GPS), TX=12 (output to GPS)
    SerialGPS.begin(9600, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
    Serial.println("GPS Serial Started (34=RX, 12=TX)");

    // 3. Connect to Wi-Fi
    WiFi.begin(ssid, password);
    Serial.print("Connecting to WiFi");
    while (WiFi.status() != WL_CONNECTED) {
        delay(500);
        Serial.print(".");
    }
    Serial.println("\nWiFi Connected!");
    Serial.print("Dashboard URL: http://");
    Serial.println(WiFi.localIP());

    // 4. Set up Server Routes
    server.on("/", []() {
        server.send(200, "text/html", index_html);
    });

    server.on("/data", []() {
        String json = "{";
        json += "\"lat\":" + String(gps.location.lat(), 6) + ",";
        json += "\"lng\":" + String(gps.location.lng(), 6) + ",";
        json += "\"sats\":" + String(gps.satellites.value());
        json += "}";
        server.send(200, "application/json", json);
    });

    server.begin();
}

void loop() {
    server.handleClient();

    // Read characters from GPS module and feed to TinyGPS++
    while (SerialGPS.available() > 0) {
        char c = SerialGPS.read();
        gps.encode(c);
        // Serial.print(c); // Uncomment to see raw NMEA data in Serial Monitor
    }
}
