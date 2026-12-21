# Audio_EQ — architektura

## Cel

Połączyć to, co było najlepsze w **Realtek HD Audio Manager / Realtek Audio Console**
(10-pasmowy EQ, efekty otoczenia, Loudness Equalization, osobne ustawienia
dla głośników i słuchawek) z wygodą **FxSound** (proste suwaki Bass/Clarity/
Ambience, presety, działa na każdej karcie dźwiękowej) — i do tego **naprawić
to, co w FxSound nie działa**: słuchawki i głośniki Bluetooth.

## Dlaczego FxSound ma problemy z BT

FxSound instaluje **wirtualną kartę dźwiękową** („FxSound Speakers”). Windows
gra do niej, a FxSound w swoim procesie przechwytuje dźwięk, przetwarza go i
wysyła dalej do *jednego* wybranego prawdziwego urządzenia. Z tego wynika
cała seria znanych problemów (patrz fora FxSound):

| Problem | Przyczyna |
|---|---|
| Słuchawki BT podłączone po starcie FxSound nie pojawiają się / brak dźwięku | aplikacja trzyma otwarty strumień do starego urządzenia i nie reaguje na nowy endpoint |
| Trzeba ustawić „FxSound Speakers” jako domyślne | cały dźwięk musi przejść przez wirtualne urządzenie |
| BT rozłącza się, gdy nic nie gra | wirtualne urządzenie przestaje wysyłać dane, BT przechodzi w uśpienie, potem nie wraca |
| Brak wsparcia mono (zestawy BT w trybie Hands-Free) | kod obsługuje tylko stereo |
| Dodatkowe opóźnienie, problemy z Teams/Discord | podwójne buforowanie + przełączanie profilu A2DP ↔ HFP |

## Nasze podejście: APO zamiast wirtualnej karty

Windows ma oficjalny mechanizm wpinania efektów w tor audio każdego
urządzenia: **Audio Processing Object (APO)**. Używa go sterownik Realteka
(stąd jego efekty), Dolby, Nahimic i Equalizer APO.

```
 Aplikacje ──► Windows Audio Engine ──► [ nasz APO: Processor ] ──► sterownik ──► słuchawki / głośnik BT
                                              ▲
                                              │ profil (pamięć współdzielona)
                         Audio_EQ Service ────┘
                         (wykrywa urządzenia,  ◄──── Audio_EQ UI (tray, EQ, presety)
                          rejestruje APO,
                          dobiera profil)
```

Zalety względem FxSound:

* **Nie zmieniamy domyślnego urządzenia.** Każde urządzenie ma swój tor;
  przełączanie słuchawki ↔ głośnik działa natywnie, tak jak w Windows.
* **Każde urządzenie ma własny profil** — słuchawki BT dostają swój EQ
  (np. z AutoEQ), głośnik BT swój („Small BT speaker”: odcięcie subbasu,
  podbicie średniego basu), głośniki laptopa swój. Jak w Realteku, tylko dla
  wszystkich urządzeń, nie tylko dla gniazd Realteka.
* **Zero dodatkowego opóźnienia** poza 1,5 ms limitera.
* **Format dowolny:** mono (HFP), stereo, 5.1, 7.1, dowolne sample rate.
  Przy przełączeniu A2DP↔HFP Windows sam tworzy nowy strumień, a APO
  dostaje nowy format (`Processor::prepare`).

Słaby punkt APO (znany z Equalizer APO): **Windows tworzy nowy endpoint przy
każdym parowaniu BT**, a sterownik po aktualizacji potrafi skasować
rejestrację. Dlatego mamy **Service**, który nasłuchuje zmian urządzeń
(`IMMNotificationClient`) i automatycznie rejestruje APO na każdym nowym
urządzeniu wyjściowym — dla BT w trybie SFX/MFX (EFX nie działa na
połączonych urządzeniach BT Stereo+Hands-Free w Windows 11).

## Moduły

| Katalog | Co | Status |
|---|---|---|
| `core/` | Przenośny silnik DSP w C++17, bez zależności, real-time safe | ✅ gotowe + testy |
| `tools/aeq_cli` | Przetwarzanie plików WAV, podgląd krzywej EQ — do testów i odsłuchu | ✅ gotowe |
| `windows/apo/` | DLL APO (COM, `IAudioProcessingObject*`) opakowujący `aeq::Processor` | ✅ test funkcjonalny w CI, czeka na test na sprzęcie |
| `windows/tool/` | `aeq.exe`: CLI + usługa (wykrywanie urządzeń, rejestracja APO, profile per urządzenie) | ✅ czeka na test na sprzęcie |
| `ui/AudioEQ` | Aplikacja WinUI 3 + zasobnik: EQ z wykresem, Smart Bass, presety, import AutoEQ, bypass | ✅ test uruchomienia + zrzuty w CI |
| `core/src/capi.cpp` | C API (`aeq_capi.dll`) — GUI używa dokładnie tego samego silnika co APO | ✅ testy |

## Tor przetwarzania (`aeq::Processor`)

```
preamp → 10-pasmowy EQ graficzny → EQ parametryczny (do 32 filtrów)
       → Bass Boost (low shelf) → Clarity (high shelf)
       → szerokość stereo → crossfeed (słuchawki) → otoczenie (reverb)
       → Loudness Equalization → wzmocnienie wyjścia → limiter (-1 dBFS)
```

* Filtry: biquady RBJ (peaking, shelfy, LP/HP, notch, band-pass, all-pass),
  stan w `double` (cicho przy niskich częstotliwościach).
* Zmiana profilu z UI jest bezpieczna wątkowo i nie blokuje wątku audio
  (`try_lock` + swap, bez alokacji w `process`).
* Limiter z look-ahead zabezpiecza przed przesterem po podbiciu basu —
  typowy problem przy „Bass Boost” w FxSound.
* Import **AutoEQ / Equalizer APO** (`ParametricEQ.txt`) — gotowe korekcje
  dla tysięcy modeli słuchawek.

## Funkcje — porównanie

| Funkcja | Realtek | FxSound | Audio_EQ |
|---|---|---|---|
| EQ graficzny 10 pasm | ✅ | ✅ (9) | ✅ |
| EQ parametryczny / AutoEQ | ❌ | ❌ | ✅ |
| Efekty otoczenia | ✅ | „Ambience” | ✅ 6 presetów + ręczne |
| Loudness Equalization | ✅ | ❌ | ✅ |
| Crossfeed dla słuchawek | ❌ | ❌ | ✅ |
| Szerokość stereo | ❌ | „Surround” | ✅ |
| Limiter (bez przesteru) | ❌ | częściowo | ✅ |
| Bas bez przykrywania wokalu (Smart Bass) | ❌ | ❌ | ✅ |
| Bas wirtualny (harmoniczne) | częściowo | ❌ | ✅ |
| Profil per urządzenie | tylko gniazda Realteka | ❌ | ✅ każde urządzenie |
| Słuchawki / głośniki BT | ❌ (inny sterownik) | problemy | ✅ cel projektu |
| Mono (BT Hands-Free) | — | ❌ | ✅ |
| Działa na dowolnej karcie | ❌ | ✅ | ✅ |

## Plan

1. **Etap 1:** silnik DSP, testy, CLI, CI. ✅
2. **Etap 2:** APO DLL + usługa + instalator. ✅ (instrukcja: `docs/INSTALL.md`)
3. **Etap 3:** UI (WinUI 3 + zasobnik), profile per urządzenie, import AutoEQ z GUI. ✅
4. Później: efekty mikrofonu (redukcja szumu, jak w Realteku), korekcja pomieszczenia.
