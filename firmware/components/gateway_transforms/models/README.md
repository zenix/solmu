# TinyML models for tinyml_inference transform

The `tinyml_inference` transform loads a TensorFlow Lite Micro model from a **flash partition**, not from the firmware binary. The pipeline config `"model"` value is the **partition label** (e.g. `"tflite_model"`). The device must have a partition with that label containing the raw `.tflite` file.

## Partition-based deployment

1. **Partition table:** The firmware uses a custom partition table that includes a data partition for the model (e.g. `tflite_model` at offset `0x3C0000`, size 256 KB). See the project's `partitions.csv`.

2. **Train and export** your model to `.tflite` (e.g. with TensorFlow/Keras; use TFLite converter with full integer quantization if possible).

3. **Flash the model** to the partition after (or at the same time as) flashing the app:
   ```bash
   esptool.py -p PORT write_flash 0x3C0000 my_model.tflite
   ```
   If the partition is larger than the model, pad the file to the partition size (e.g. with `0xFF`) or flash only the model bytes; the transform uses the mapped partition and TFLite reads the flatbuffer from the start.

4. **Config:** In your pipeline JSON, set `"model": "tflite_model"` (or whatever partition label you use). The transform will find the partition by label and memory-map it; the model is never copied into RAM.

## Updating the model

- **Firmware OTA** updates only the app slots (`ota_0` / `ota_1`); the model partition is unchanged.
- **Model OTA** via MQTT (`ota_model.c`): accepts chunked TFLite transfers with SHA-256 integrity + HMAC-SHA256 authentication (ATECC608B slot 1) and monotonic version counter. The version check happens **before** partition erase to prevent replay-triggered data loss. Model OTA requires the ATECC608B to be available.
- **Manual re-flash**: `esptool.py write_flash 0x3C0000 new_model.tflite`

## No compiled-in model

Models are **not** compiled into the firmware. There is no lookup table or C array; the only way to load a model is from a partition whose label matches the config `"model"` string.
