# Audio_EQ

Systemowy equalizer i efekty dźwięku dla Windows — połączenie Realtek HD Audio
Manager i FxSound, ale działający poprawnie ze słuchawkami i głośnikami
Bluetooth, z osobnym profilem dla każdego urządzenia.

Szczegóły i uzasadnienie: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Stan

Etap 1: przenośny silnik DSP (`core/`) z testami i narzędziem CLI.
Integracja z Windows (APO, usługa, UI) — kolejne etapy.

## Budowanie

```sh
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release
```

## Wypróbuj na pliku WAV

```sh
build/aeq_cli --list
build/aeq_cli muzyka.wav wynik.wav --preset Rock --bass 6 --preamp auto
build/aeq_cli muzyka.wav wynik.wav --peq "HD 600 ParametricEQ.txt" --crossfeed 0.4
build/aeq_cli --response --preset "Small BT speaker"
```
