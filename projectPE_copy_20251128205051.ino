#define emailSenderAccount    "sender@gmail.com"   // Put the sender email
#define emailSenderPassword   "APP_PASSWORD_HERE"  // Gmail application password
String inputMessage = "receiver@gmail.com";   // Receiver email address
#include <WiFi.h>
#include <AsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include "ESP32_MailClient.h"

// WiFi credentials

const char* ssid = "YOUR_WIFI_NAME";
const char* password = "YOUR_WIFI_PASSWORD";

// SMTP settings
#define smtpServer            "smtp.gmail.com"
#define smtpServerPort        465
#define emailSubject          "ALERTE! Fuite de Gaz Détectée"

// Buzzer + LEDs
#define BUZZER_PIN 26       // Active buzzer
#define GREEN_LED 14        // Green LED
#define RED_LED   27        // Red LED
#define GAS_SENSOR_PIN 35   // Broche du capteur de gaz (Analogique)

// Variables globales
String enableEmailChecked = "checked";
String inputMessage2 = "true";
String inputMessage3 = "150";
String lastgaslevel = "0.0";

// Intervalle pour lecture et log du gaz
const long GAS_READ_INTERVAL = 1000; // 1 seconde

// HTML du dashboard
const char index_html[] PROGMEM = R"rawliteral(
<!DOCTYPE HTML>
<html>
<head>
    <title>Surveillance de Gaz ESP32</title>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1">
    <style>
        body { font-family: Arial, sans-serif; background-color: #f4f4f9; margin: 0; padding: 0; display: flex; flex-direction: column; align-items: center; }
        .container { background-color: #ffffff; padding: 25px; border-radius: 12px; box-shadow: 0 4px 8px rgba(0, 0, 0, 0.1); max-width: 600px; width: 90%; margin-top: 20px; }
        h1 { color: #333; text-align: center; border-bottom: 2px solid #eee; padding-bottom: 10px; }
        h2 { color: #555; margin-top: 20px; }
        .gas-display { text-align: center; margin: 25px 0; padding: 20px; border-radius: 8px; background-color: #e8f0fe; }
        #gasValue { font-size: 3em; font-weight: bold; color: #007bff; display: block; }
        .label { font-size: 1.2em; color: #777; margin-top: 5px; }
        form { display: flex; flex-direction: column; gap: 15px; }
        label { font-weight: bold; color: #444; }
        input[type="email"], input[type="number"] { padding: 10px; border: 1px solid #ccc; border-radius: 5px; width: 100%; box-sizing: border-box; }
        .checkbox-group { display: flex; align-items: center; gap: 10px; }
        input[type="checkbox"] { width: 20px; height: 20px; }
        input[type="submit"] { background-color: #28a745; color: white; padding: 12px; border: none; border-radius: 5px; cursor: pointer; font-size: 1em; transition: background-color 0.3s; }
        input[type="submit"]:hover { background-color: #218838; }
        .status-message { text-align: center; margin-top: 20px; padding: 10px; border-radius: 5px; background-color: #ffc107; color: #333; font-weight: bold; display: none; }
    </style>
</head>
<body>
    <div class="container">
        <h1>🚨 Surveillance de Fuite de Gaz (ESP32)</h1>
        
        <h2>Niveau de Gaz Actuel</h2>
        <div class="gas-display">
            <span id="gasValue">%GASVALUE%</span>
            <span class="label">%</span>
        </div>
        
        <h2>Paramètres d'Alerte</h2>
        <div id="statusMessage" class="status-message"></div>

        <form action="/get" method="GET" id="settingsForm">
            <label for="email_input">Adresse E-mail du Destinataire :</label>
            <input type="email" name="email_input" value="%EMAIL_INPUT%" required>

            <label for="threshold_input">Seuil de Gaz (en %) :</label>
            <input type="number" step="0.1" name="threshold_input" value="%THRESHOLD%" required>

            <div class="checkbox-group">
                <label for="enable_email_input">Activer Notification par E-mail :</label>
                <input type="checkbox" name="enable_email_input" value="true" %ENABLE_EMAIL%>
            </div>
            
            <input type="submit" value="Enregistrer les Paramètres">
        </form>
    </div>

    <script>
        function updateGasValue() {
            var xhr = new XMLHttpRequest();
            xhr.onreadystatechange = function() {
                if (this.readyState == 4 && this.status == 200) {
                    document.getElementById("gasValue").innerHTML = parseFloat(this.responseText).toFixed(2);
                    var gasLevel = parseFloat(this.responseText);
                    var thresholdInput = document.querySelector('input[name="threshold_input"]');
                    if (thresholdInput) {
                        var threshold = parseFloat(thresholdInput.value);
                        var color = (gasLevel > threshold) ? '#dc3545' : '#007bff';
                        document.getElementById("gasValue").style.color = color;
                    }
                }
            };
            xhr.open("GET", "/gasvalue", true);
            xhr.send();
        }

        setInterval(updateGasValue, 1000);

        document.getElementById('settingsForm').onsubmit = function(event) {
            event.preventDefault(); 
            var form = event.target;
            var xhr = new XMLHttpRequest();
            xhr.open(form.method, form.action);
            xhr.onload = function() {
                if (xhr.status === 200) {
                    var statusDiv = document.getElementById('statusMessage');
                    statusDiv.innerHTML = 'Paramètres enregistrés avec succès !';
                    statusDiv.style.display = 'block';
                    statusDiv.style.backgroundColor = '#d4edda';
                    statusDiv.style.color = '#155724';
                    setTimeout(function(){ statusDiv.style.display = 'none'; }, 3000);
                }
            };
            xhr.send(new URLSearchParams(new FormData(form)));
        };
    </script>
</body>
</html>)rawliteral";

// ---------------- SERVER ----------------
AsyncWebServer server(80);

void notFound(AsyncWebServerRequest *request) {
  request->send(404, "text/plain", "Not found");
}

String processor(const String& var) {
  if (var == "GASVALUE") return lastgaslevel;
  else if (var == "EMAIL_INPUT") return inputMessage;
  else if (var == "ENABLE_EMAIL") return enableEmailChecked;
  else if (var == "THRESHOLD") return inputMessage3;
  return String();
}

// Email
bool emailSent = false;
SMTPData smtpData;
unsigned long previousGasReadMillis = 0;
unsigned long ledMillis = 0;
bool dangerState = false;
void sendCallback(SendStatus msg);

// ---------------- SETUP ----------------
void setup() {
  Serial.begin(115200);

  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(GREEN_LED, OUTPUT);
  pinMode(RED_LED, OUTPUT);

  digitalWrite(BUZZER_PIN, LOW);
  digitalWrite(GREEN_LED, HIGH);
  digitalWrite(RED_LED, LOW);

  WiFi.begin(ssid, password);
  if (WiFi.waitForConnectResult() != WL_CONNECTED) {
    Serial.println("WiFi Failed!");
    return;
  }

  Serial.print("ESP IP Address: http://");
  Serial.println(WiFi.localIP());

  server.on("/", HTTP_GET, [](AsyncWebServerRequest *request){
    request->send_P(200, "text/html", index_html, processor);
  });

  server.on("/gasvalue", HTTP_GET, [](AsyncWebServerRequest *request){
    request->send(200, "text/plain", lastgaslevel);
  });

  server.on("/get", HTTP_GET, [](AsyncWebServerRequest *request){
    if (request->hasParam("email_input")) inputMessage = request->getParam("email_input")->value();
    if (request->hasParam("enable_email_input")) {
      inputMessage2 = "true";
      enableEmailChecked = "checked";
    } else {
      inputMessage2 = "false";
      enableEmailChecked = "";
    }
    if (request->hasParam("threshold_input")) inputMessage3 = request->getParam("threshold_input")->value();
    request->send(200, "text/plain", "Settings updated.");
  });

  server.begin();
}

// ---------------- LOOP ----------------
void loop() {
  unsigned long currentMillis = millis();
  float threshold = inputMessage3.toFloat();

  float gas_raw = analogRead(GAS_SENSOR_PIN);
  float gas_value = (gas_raw / 1023.0) * 100.0;
  bool newDangerState = (gas_value > threshold);

  if (currentMillis - previousGasReadMillis >= GAS_READ_INTERVAL) {
    previousGasReadMillis = currentMillis;
    lastgaslevel = String(gas_value);
    Serial.print("Gas: "); Serial.println(gas_value);

    if (newDangerState != dangerState) {
      dangerState = newDangerState;
      if (dangerState) {
        if (!emailSent && inputMessage2 == "true") {
          String msg = "Gas Level above threshold! Current level: " + lastgaslevel + "%";
          if (sendEmailNotification(msg)) emailSent = true;
        }
      } else {
        if (emailSent && inputMessage2 == "true") {
          String msg = "Gas Level returned to normal. Current level: " + lastgaslevel + "%";
          if (sendEmailNotification(msg)) emailSent = false;
        }
      }
    }
  }

  const unsigned long redInterval = 400;
  if (newDangerState) {
    digitalWrite(BUZZER_PIN, HIGH);
    digitalWrite(GREEN_LED, LOW);
    if (currentMillis - ledMillis >= redInterval) {
      ledMillis = currentMillis;
      digitalWrite(RED_LED, !digitalRead(RED_LED));
    }
  } else {
    digitalWrite(BUZZER_PIN, LOW);
    digitalWrite(GREEN_LED, HIGH);
    digitalWrite(RED_LED, LOW);
  }
}

// ---------------- EMAIL ----------------
bool sendEmailNotification(String emailMessage) {
  smtpData.setLogin(smtpServer, smtpServerPort, emailSenderAccount, emailSenderPassword);
  smtpData.setSender("ESP32_Gas_Alert", emailSenderAccount);
  smtpData.setPriority("High");
  smtpData.setSubject(emailSubject);
  smtpData.setMessage(emailMessage, true);
  smtpData.addRecipient(inputMessage);
  smtpData.setSendCallback(sendCallback);

  if (!MailClient.sendMail(smtpData)) {
    Serial.println("Email error: " + MailClient.smtpErrorReason());
    return false;
  }

  smtpData.empty();
  return true;
}

void sendCallback(SendStatus msg) {
  Serial.println(msg.info());
  if (msg.success()) Serial.println("----------------");
}