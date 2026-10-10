#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
Generate a minimal TFLite model for system test ST020: 1 float input, 1 float output (identity).
Requires: pip install tensorflow (or tensorflow-cpu)
Output: minimal_identity.tflite (path as first arg, or stdout dir)
"""
import os
import sys

def main():
    try:
        import tensorflow as tf
    except ImportError:
        print("gen_minimal_model.py: tensorflow not found. Install with: pip install tensorflow", file=sys.stderr)
        sys.exit(1)

    out_path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
        os.path.dirname(__file__), "..", "data", "minimal_identity.tflite")
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)

    # Minimal model: one input, one output, identity (single dense layer 1->1, linear)
    model = tf.keras.Sequential([
        tf.keras.layers.Input(shape=(1,), dtype=tf.float32),
        tf.keras.layers.Dense(1, use_bias=False, kernel_initializer="ones"),
    ])
    model.compile(optimizer="adam", loss="mse")
    # So output ≈ input (weights = 1)

    converter = tf.lite.TFLiteConverter.from_keras_model(model)
    converter.target_spec.supported_ops = [tf.lite.OpsSet.TFLITE_BUILTINS, tf.lite.OpsSet.SELECT_TF_OPS]
    tflite_model = converter.convert()

    with open(out_path, "wb") as f:
        f.write(tflite_model)
    print(out_path, flush=True)

if __name__ == "__main__":
    main()
