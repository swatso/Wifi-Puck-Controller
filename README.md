# Wi-Fi Puck Controller

An ESP8266 Wemos D1 mini Pro on a battery-powered moving puck controls two
SG90 servos that raise and lower magnets beneath a diorama. MQTT commands
move both servos smoothly between their configured positions over two seconds.
At startup the servos are commanded to their off positions before the
active-high servo power output is enabled. They remain attached for two seconds
to reach those positions, then detach. Later commands attach only servos that
need to move and detach them after the move and final control pulse. Without
position feedback, timing assumes the servos can reach their targets in time;
detached servos do not actively hold their positions. The onboard LED is on
while Wi-Fi is connected.

## Configuration

Edit the pin and pulse-width `#define`s at the top of `src/main.cpp` for your
wiring and mechanism. The supplied D1, D2 and D5 assignments and 1000/2000 µs
positions are placeholders; check the travel limits before connecting the
mechanism. The ESP8266 Servo library accepts pulse widths from 200 to 3000 µs;
choose safe values for your servos and mechanism. The servos and their power
switch need a suitable supply and common ground with the ESP8266.

Connect the active-high POWER_ON signal to D6 (GPIO12). Use an external
pull-down so it reads low when the supply being monitored is absent, and ensure
the signal stays within the ESP8266's 3.3 V GPIO limits (use a suitable voltage
divider or interface if necessary). D6 is no longer an ALIVE output.

Connect D0 (GPIO16) to RST for timed deep-sleep wake-up. The ESP8266 must retain
power while sleeping; waking resets the device and reruns setup. Ensure the
servo power switch is held off by hardware during reset and sleep, such as with
an appropriate pull-down on its active-high control input; the GPIO cannot
guarantee the switch state throughout these periods.

Create these local, plaintext files in the project's `data` directory:

* `host.txt`: a unique Wi-Fi hostname, also used as the MQTT client ID.
* `ssid.txt`: Wi-Fi network name.
* `pass.txt`: Wi-Fi password (an empty file for an open network).

Use one value per file. A trailing newline is removed; other spaces are
preserved. These files are ignored by Git and must be uploaded to LittleFS
separately from the firmware. Missing or invalid files prevent Wi-Fi connection
until corrected and the device restarted. Hostnames and SSIDs must not be empty
and are limited to 32 bytes; passwords are limited to 64 bytes.

The controller connects to the MQTT broker at `192.168.0.2:1883` and subscribes
to `track/turnout/node2B/Attach`. A payload beginning with uppercase `T` raises
both magnets; any other payload, including an empty one, lowers them.
It also subscribes to `track/turnout/node2B/KeepAlive`. Only a payload beginning
with uppercase `T` resets the five-minute keep-alive timer. The timer starts at
startup and continues even if Wi-Fi, MQTT, or configuration is unavailable.
If it expires, the controller turns off servo power and enters deep sleep for
30 seconds. On every startup or timed wake, it checks POWER_ON before enabling
the servos: if low, it keeps servo power off and sleeps for another 30 seconds;
if high, it starts normally with a fresh five-minute keep-alive timer. POWER_ON
is checked at startup, not continuously while running.
Publish keep-alives without the MQTT retain flag: a retained message could
otherwise reset the timer on reconnection even after the sender has stopped.
The timeout is checked by the main loop, so blocking network operations can
delay it.
Once per minute while MQTT is connected, it publishes the battery voltage in
volts as decimal text with two decimal places to
`track/sensor/node2B/Battery`, the node uptime in whole minutes as an integer to
`track/sensor/node2B/UpTime`, and the Wi-Fi RSSI in dBm as an integer to
`track/sensor/node2B/RSSI`. It also publishes the integer `nodeStatus` as
decimal text to `track/sensor/node2B/Status` once per minute, on connection,
and whenever `setNodeStatus()` changes it. Status `2` means Good and is set at
the end of setup; status `0` means offline and is sent as the MQTT Last Will.
Status messages and the Last Will are not retained. A status change made while
disconnected is published after reconnection. The integer `nodeError` is
published as decimal text to `track/sensor/node2B/Error` once per minute, on
connection, and whenever `setNodeError()` changes it. It is set to `0` at the
end of setup. Error messages are not retained, and changes made while
disconnected are published after reconnection.

The A0 reading is scaled by 0.005122 V per ADC count (781 counts at 4 V). Use an
appropriate voltage divider and respect the board's A0 input limits.

## Clone, build and upload

Install [Visual Studio Code](https://code.visualstudio.com/) and its
[PlatformIO IDE extension](https://platformio.org/platformio-ide). Clone and
open the project:

```sh
git clone https://github.com/swatso/Wifi-Puck-Controller.git
cd Wifi-Puck-Controller
code .
```

Create the three files described above, connect the board by USB, then use
PlatformIO's **Build**, **Upload**, and **Upload Filesystem Image** commands.
The filesystem image must be uploaded after creating or changing the files.
Alternatively, with PlatformIO Core installed:

```sh
pio run
pio run -t upload
pio run -t uploadfs
```
