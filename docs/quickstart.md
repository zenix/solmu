# Quickstart: a stock DevKit to messages in a broker

By the end of this guide an ESP32-C6 DevKit will run the SOLMU firmware. It
will subscribe to a topic on a local MQTT broker, run each message through a
pipeline, and publish the result to another topic. It takes about 30 minutes.

> [!WARNING]
> This guide uses the **insecure development profile**. No secure element is
> fitted, so credentials are encrypted with a fixed, publicly known key, and
> signed config/model updates over MQTT are switched off. Use it to evaluate
> SOLMU, never for a deployment. See [security-model.md](security-model.md).

## What you need

- An **ESP32-C6 DevKit**, for example ESP32-C6-DevKitC-1, and a USB-C data
  cable.
- A Linux or macOS computer with **Docker** (Compose v2) and **Python 3**.
  Windows works through WSL2, but you will have to work out the USB passthrough
  yourself.
- A **2.4 GHz Wi-Fi network** that both the DevKit and your computer are on.

## 1. Start a local MQTT broker

```bash
git clone https://github.com/zenix/solmu.git
cd solmu
docker compose -f dev/mqtt/docker-compose.yml up -d
```

This starts Mosquitto on port 1883 with **anonymous access**. It is for
development only, so keep it on a trusted network. Write down your computer's
LAN IP address (`ip -4 addr` or `ipconfig getifaddr en0`). The DevKit will
connect to it.

## 2. Build the firmware

```bash
cd firmware
./build.sh --devkit
```

The build runs inside the official `espressif/idf:v5.5.3` Docker image, so you
don't need a local ESP-IDF. The first build downloads the image and takes a few
minutes. The output goes to `firmware/build-devkit/`.

## 3. Flash it

Connect the DevKit's **USB** port, not the "UART" port: the console uses the
chip's native USB Serial/JTAG. Then:

```bash
python3 -m pip install --user esptool pyserial
cd build-devkit
python3 -m esptool --chip esp32c6 -p PORT -b 460800 write_flash "@flash_args"
cd ..
```

`PORT` is typically `/dev/ttyACM0` on Linux or `/dev/cu.usbmodem*` on macOS.
On Linux you may first need to add your user to the `dialout` group.

## 4. Open the serial console and set Wi-Fi

```bash
python3 -m serial.tools.miniterm PORT 115200
```

Press Enter to get the `gw>` prompt. You will see warnings that no secure
element was found. Those are expected in dev mode.

```
gw> wifi set
SSID: your-network
Password: ********
```

The gateway saves the credentials and reboots. Reconnect miniterm if your
terminal dropped the port. Check the connection with `wifi get`.

## 5. Load a pipeline

[`firmware/examples/quickstart_config.json`](../firmware/examples/quickstart_config.json)
is a one-pipeline config: subscribe to `solmu/in`, forward to `solmu/out`.
Replace `BROKER_IP` with your computer's LAN IP, then paste the whole line
after `config set`:

```
gw> config set {"pipelines":[{"id":"qs","ingress":{"type":"mqtt_sub","config":{"broker":"mqtt://192.168.1.10:1883","topic":"solmu/in"}},"stages":[],"egress":[{"type":"mqtt_pub","config":{"broker":"mqtt://192.168.1.10:1883","topic":"solmu/out"}}]}]}
```

The router reloads straight away; it doesn't reboot. `status` shows the
pipeline and the message pool.

> [!NOTE]
> The serial console accepts commands of up to 255 characters. The one above
> only just fits, so there is no room to add a stage. On a DevKit without a
> secure element there is currently no working way to load a larger config:
> MQTT config updates are disabled, and the portal's serial push uses the same
> console. Raising `repl_config.max_cmdline_length` in
> `firmware/components/gateway_diagnostics/serial_cli.c` and rebuilding should
> help, but this is untested.

## 6. Send data through it

In a second terminal on your computer:

```bash
cd solmu/dev/mqtt
docker compose exec mosquitto mosquitto_sub -t 'solmu/#' -v
```

In a third terminal:

```bash
cd solmu/dev/mqtt
docker compose exec mosquitto mosquitto_pub -t solmu/in -m '{"device_id":"temp_01","value":21.5}'
```

The subscriber should print your message on `solmu/in`, and the gateway's
output on `solmu/out`. **Data is flowing.**

To see what filters and transforms can do, read
[CONFIGURATION.md](../firmware/CONFIGURATION.md). Configs that use them are
usually too long for the serial console, as explained in step 5.

## 7. Optional: the control portal

The portal is a web UI for authoring pipelines, devices and credentials, and
for pushing them to gateways.

> [!CAUTION]
> The portal has **no authentication**. Keep it on localhost (the default).

```bash
cd solmu/portal
cp .env.example .env
# Set POSTGRES_PASSWORD, and generate CREDENTIAL_ENCRYPTION_KEY with:
python3 -c "import base64,os; print(base64.urlsafe_b64encode(os.urandom(32)).decode())"
docker compose up -d --build
```

Then open <http://localhost:3000>.

On a DevKit in dev mode, MQTT config pushes are disabled, because the gateway
refuses unsigned config updates. Use the portal's **serial** push instead:

1. Copy `docker-compose.override.yml.example` to `docker-compose.override.yml`
   to give the backend access to USB serial devices.
2. Restart the portal.
3. On the **Deploy** page, choose the serial target and push your configuration.
   This only works for configs that fit the 255-character console limit (step 5).

## Where to go next

- [security-model.md](security-model.md): what the ATECC608B adds, and what
  dev mode gives up.
- [firmware/README.md](../firmware/README.md): every ingress, filter,
  transform and egress module, the serial CLI, and writing your own plugin.
- [firmware/CONFIGURATION.md](../firmware/CONFIGURATION.md): the full config
  reference, including AWS IoT, Azure IoT Hub and GCP.
- [hardware/README.md](../hardware/README.md): the SOLMU board.

If you got stuck, the guide has a gap. Please open an issue saying which step
went wrong and what you saw.
