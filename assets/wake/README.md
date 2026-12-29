# Wake-word models

This directory holds the self-trained microWakeWord (v2 manifest format) pairs:

- `hey_groky.tflite` and `hey_groky.json` for "Hey Groky"
- `hey_grok_bot.tflite` and `hey_grok_bot.json` for "Hey Grok Bot"
- optional `hey_grok.tflite` and `hey_grok.json` for "Hey Grok"

The firmware build reads each JSON manifest for `wake_word`, `probability_cutoff`, `sliding_window_size`, and `tensor_arena_size`. The shipped `hey_groky.json` and `hey_grok_bot.json` manifests both use `probability_cutoff` 0.99. See [docs/WAKE_WORD.md](../../docs/WAKE_WORD.md).

The trained `hey_groky` and `hey_grok_bot` pairs are included. The optional `hey_grok` model is not included. Do not add placeholder `.tflite` files. A flashable firmware image needs the required pairs above.
