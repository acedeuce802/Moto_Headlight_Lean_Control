# 🏍️ Motorcycle Cornering Lights Controller

An ESP32-based intelligent cornering light system that automatically activates auxiliary lights based on motorcycle lean angle, calculated in real-time using dual laser distance sensors.

## 📋 Overview

This project uses two time-of-flight laser distance sensors mounted on the motorcycle to measure ground clearance on each side. By calculating the difference in these measurements, the system determines the lean angle and automatically activates the appropriate cornering light to improve visibility during turns.

## ✨ Features

- **Automatic Lean Angle Detection** - Real-time calculation using dual DFRobot SEN0590 laser distance sensors
- **Smart Light Control** - Hysteresis prevents flickering, smooth activation/deactivation
- **Web Interface** - Full configuration and monitoring via WiFi
  - Real-time dashboard with live sensor readings
  - Calibration page for sensor spacing and thresholds
  - WiFi configuration (AP mode or connect to existing network)
  - Web-based OTA firmware updates (no Arduino IDE required!)
- **Safety Features** - Lights turn off automatically on sensor errors
- **Flexible Mounting** - Adjustable sensor spacing (default 800mm)
- **Persistent Settings** - All configuration stored in EEPROM

## 🔧 Hardware Requirements

### Main Components
- **Microcontroller:** Seeed Xiao ESP32-C6
- **Distance Sensors:** 2x DFRobot SEN0590 Laser Distance Sensors (4m range, I2C, IP67)
- **I2C Multiplexer:** TCA9548A (for managing dual sensors with same address)
- **MOSFETs:** 2x IRF9540 P-Channel MOSFETs for high-side switching
- **Auxiliary Lights:** 2x 12V LED fog lights (96W/pair recommended)

### Circuit Protection
- **TVS Diode:** 1.5KE18CA (mandatory for motorcycle electrical protection)
- **Buck Converter:** MP1584 (with additional filtering)
- **Fuses:** 5A per light circuit, 15A main feed

### Supporting Components
- NPN transistors (2N2222) for MOSFET gate drive
- 1kΩ resistors (MOSFET gate drive)
- 10kΩ resistors (MOSFET pull-up)
- Diodes (1N4007 or similar) for manual override merge

## 📐 Pin Configuration (ESP32-C6)

| Function | Pin Label | GPIO | Notes |
|----------|-----------|------|-------|
| Left Light Control | D2 | GPIO2 | P-Channel MOSFET gate (via NPN) |
| Right Light Control | D3 | GPIO21 | P-Channel MOSFET gate (via NPN) |
| I2C Data (SDA) | D4 | GPIO22 | To TCA9548A multiplexer |
| I2C Clock (SCL) | D5 | GPIO23 | To TCA9548A multiplexer |

## 🔌 Wiring Diagram

### Sensor Connection (via TCA9548A)
```
ESP32-C6 D4 (GPIO22) → TCA9548A SDA
ESP32-C6 D5 (GPIO23) → TCA9548A SCL
ESP32-C6 3.3V → TCA9548A VCC
ESP32-C6 GND → TCA9548A GND

TCA9548A Channel 0 (SD0/SC0) → Left DFRobot Sensor (SDA/SCL)
TCA9548A Channel 1 (SD1/SC1) → Right DFRobot Sensor (SDA/SCL)

Sensors VCC → 3.3V or 5V (sensor supports both)
Sensors GND → GND
```

### P-Channel MOSFET Circuit (per light)
```
12V Bus → P-Channel MOSFET Source (IRF9540)
          MOSFET Drain → [Diode] → Relay Coil (+)
          Relay Coil (-) → GND

MOSFET Gate Control:
ESP32 GPIO → [1kΩ] → NPN Driver Base (2N2222)
                      NPN Collector → MOSFET Gate
                      NPN Emitter → GND
12V → [10kΩ Pull-up] → MOSFET Gate
```

**Operation:**
- GPIO LOW → NPN OFF → Gate at 12V → MOSFET OFF (light off)
- GPIO HIGH → NPN ON → Gate at GND → MOSFET ON (light on)

### Power Protection (MANDATORY)
```
12V Battery (+) → 15A Fuse → TVS Diode (1.5KE18CA) → Buck Converter → ESP32
                              ↓
                             GND
```

## 🚀 Getting Started

### 1. Hardware Assembly
1. Mount DFRobot SEN0590 sensors on motorcycle frame (default 800mm apart)
2. Connect sensors to TCA9548A multiplexer
3. Wire TCA9548A to ESP32-C6
4. Build P-Channel MOSFET circuits for each light
5. Install TVS diode and power protection
6. Mount auxiliary LED fog lights

### 2. Software Installation
1. Open `Moto_Headlight_Lean_Control.ino` in Arduino IDE
2. Install required libraries (all built-in with ESP32 board support):
   - Wire
   - WiFi
   - WebServer
   - ESPmDNS
   - ArduinoOTA
   - Update
   - Preferences
3. Select board: **Seeed Studio XIAO ESP32C6**
4. Upload to ESP32-C6

### 3. Initial Configuration
1. Power on the ESP32-C6
2. Connect to WiFi AP: `Cornering-Lights` (password: `cornering123`)
3. Navigate to: `http://192.168.5.1`
4. Configure sensor spacing in Calibration page
5. Adjust lean angle threshold (default: 15°)
6. Optionally configure WiFi credentials to connect to home network

## 🌐 Web Interface

### Dashboard (`/`)
- **Real-time monitoring** (updates every 500ms)
- Left/right sensor distances
- Current lean angle
- Light status indicators
- System uptime and error count

### Calibration (`/calibrate`)
- **Sensor spacing** - Distance between sensor centers (mm)
- **Lean threshold** - Angle to activate lights (degrees)
- **Hysteresis** - Prevents flickering (degrees)
- **Sensor offsets** - Individual calibration adjustments
- **Sample interval** - Sensor reading frequency (ms)

### Configuration (`/config`)
- **Device name** - Custom name for mDNS and AP SSID
- **WiFi credentials** - Connect to existing network
- **AP password** - Set custom password for AP mode
- **Reset to defaults** - Factory reset option

### OTA Update (`/update`)
- **Web upload** - Upload .bin firmware directly from browser
- **Progress bar** - Real-time upload progress
- **Arduino IDE method** - Network OTA support

## 📊 Technical Specifications

### DFRobot SEN0590 Sensors
- **Range:** 2-400cm (4 meters)
- **Accuracy:** ±1cm (<25cm), ±4% (>25cm)
- **Response Time:** 19-38ms
- **Detection Angle:** 19°
- **Waterproof:** IP67
- **I2C Address:** 0x74 (custom DFRobot protocol)

### Lean Angle Calculation
```
Lean Angle = arctan((RightDistance - LeftDistance) / SensorSpacing) × (180/π)
```
- Positive angle = leaning left → left light activates
- Negative angle = leaning right → right light activates

### Power Consumption
- **ESP32-C6:** ~100mA active
- **Sensors:** <20mA each
- **Total system:** ~140mA @ 5V (excluding lights)

### LED Fog Lights
- **Voltage:** 12V-16V
- **Power:** 48W per light (low beam)
- **Current:** 4A per light
- **Lumens:** 10,000LM per pair
- **Waterproof:** IP67

## ⚙️ Configuration Parameters

| Parameter | Default | Range | Description |
|-----------|---------|-------|-------------|
| Sensor Spacing | 800mm | 100-2000mm | Distance between sensor centers |
| Lean Threshold | 15° | 5-45° | Angle to activate lights |
| Hysteresis | 3° | 1-10° | Turn-off threshold = threshold - hysteresis |
| Min Distance | 50mm | 20-500mm | Minimum valid sensor reading |
| Max Distance | 2000mm | 500-4000mm | Maximum valid sensor reading |
| Sample Interval | 100ms | 50-500ms | Time between readings |

## 🔒 Safety Features

1. **Sensor Error Handling** - Lights turn OFF on sensor failure
2. **Hysteresis** - Prevents rapid flickering during transitions
3. **Voltage Spike Protection** - TVS diode protects against alternator spikes
4. **Manual Override Capability** - Optional DPDT switch for manual control
5. **Watchdog** - System monitors sensor validity continuously

## 📡 Network Configuration

### Access Point Mode (Default)
- **SSID:** `Cornering-Lights`
- **Password:** `cornering123`
- **IP Address:** `192.168.5.1` (no conflict with other devices!)
- **mDNS:** `http://cornering-lights.local`

### Station Mode
- Connect to existing WiFi network via Configuration page
- Device will attempt connection on boot
- Falls back to AP mode if connection fails

## 🔄 Firmware Updates

### Method 1: Web Upload (Easiest)
1. In Arduino IDE: **Sketch → Export Compiled Binary**
2. Navigate to `http://192.168.5.1/update`
3. Select the `.bin` file
4. Click "Upload Firmware"
5. Device restarts automatically with new firmware

### Method 2: Arduino IDE OTA
1. **Tools → Port → Network Ports**
2. Select: `Cornering-Lights @ 192.168.5.1`
3. Upload sketch normally

## 🛠️ Troubleshooting

### Sensors Not Detected
- Verify I2C connections (SDA/SCL not swapped)
- Check TCA9548A address (default: 0x70)
- Verify sensor power (3.3V or 5V)
- Use I2C scanner to confirm sensor addresses (0x74)

### Lights Not Activating
- Check MOSFET connections (Source, Drain, Gate)
- Verify GPIO output (GPIO2 and GPIO21)
- Test NPN transistor operation
- Check 10kΩ pull-up resistor on MOSFET gate

### WiFi Connection Issues
- Ensure AP IP is 192.168.5.1 (not conflicting)
- Try mDNS: `http://cornering-lights.local`
- Reset WiFi credentials in Configuration page
- Device falls back to AP mode if STA connection fails

### Erratic Sensor Readings
- Check sensor mounting (vibration isolation)
- Verify sensor spacing measurement
- Adjust calibration offsets
- Increase sample interval if too sensitive

## 📝 License

This project is licensed under the MIT License - see the LICENSE file for details.

## 🙏 Acknowledgments

- DFRobot for SEN0590 sensor protocol documentation
- Seeed Studio for Xiao ESP32-C6 platform
- Motorcycle community for lean angle detection methodology

## 📧 Contact

For questions, issues, or contributions, please open an issue on GitHub.

---

**⚠️ Safety Disclaimer:** This system is designed as a supplemental safety aid. Always ride within your skill level and obey all traffic laws. Proper installation and testing is critical. The author assumes no liability for improper installation or use.
