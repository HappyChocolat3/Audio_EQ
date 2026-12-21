# Audio_EQ — instalacja i pierwsze kroki (wersja testowa)

> To jest wersja **testowa**. Po instalacji uruchom **Audio_EQ** z menu Start
> (ikona „EQ” w zasobniku obok zegara). Wszystko poniżej da się też zrobić
> poleceniem `aeq` w terminalu.
> Wszystko da się w pełni cofnąć (`uninstall.ps1` przywraca oryginalne
> ustawienia efektów każdego urządzenia).

## Instalacja

1. Rozpakuj paczkę `Audio_EQ-win-x64.zip`.
2. Kliknij Start prawym → **Terminal (administrator)**.
3. Przejdź do folderu i uruchom:
   ```powershell
   cd "$env:USERPROFILE\Downloads\Audio_EQ-win-x64"
   powershell -ExecutionPolicy Bypass -File .\install.ps1
   ```
   Dźwięk zniknie na ~2 sekundy (restart usługi Windows Audio) — to normalne.
4. Otwórz **nowe** okno terminala (żeby zadziałało polecenie `aeq`) i sprawdź:
   ```powershell
   aeq list
   ```
   Przy każdym urządzeniu powinno być `Audio_EQ: attached`.

## Twoje urządzenia

### Creative Stage SE

Jeśli nazwa urządzenia w Windows zawiera „Stage SE”, Audio_EQ **sam**
nałoży preset „Creative Stage SE”: **Smart Bass** (mocny bas, który nie
przykrywa wokalu — podbija tylko najniższe pasmo i sam się wycofuje przy
głośnym basie), bas wirtualny (harmoniczne dla głośnika bez subwoofera),
lekkie odchudzenie „buczenia” przy 250 Hz, poszerzenie sceny. W aplikacji:
wybierz preset z listy. W terminalu:

```powershell
aeq preset "Stage" "Creative Stage SE"
```

Wskazówka: jeśli możesz, podłącz Stage SE **kablem USB** zamiast przez BT —
brak kompresji SBC i brak przełączania w tryb zestawu słuchawkowego
(dźwięk „jak z telefonu” podczas rozmów na Discordzie/Teams).

### Razer Kraken (jack, przez sterownik Realtek)

W `presets\autoeq\` są gotowe korekcje AutoEQ dla Kraken X, Kraken Pro V2
i Kraken Tournament Edition. Wybierz swój model:

```powershell
aeq profile "Headphones" "$env:ProgramData\Audio_EQ\presets\autoeq\Razer Kraken X.txt"
```

Audio_EQ *opakowuje* efekty Realteka zamiast je usuwać — korektor działa
nad nimi.

**Ważne — Realtek i gniazdo słuchawkowe:** domyślnie Realtek pokazuje głośniki
i słuchawki jako **jedno** urządzenie „Speakers/Głośniki”, które tylko
przełącza wyjście po włożeniu wtyczki. Wtedy słuchawki i głośniki mają
wspólny profil. Żeby dostać osobny profil dla słuchawek, w **Realtek Audio
Console** → Ustawienia zaawansowane urządzenia włącz opcję w stylu
„Odtwarzaj różne strumienie audio na przednim i tylnym wyjściu” (nazwa
zależy od wersji). Pojawi się osobne urządzenie dla przedniego gniazda.

## Polecenia

| Polecenie | Co robi |
|---|---|
| `aeq list` | urządzenia, stan, przypisany profil |
| `aeq presets` | lista wbudowanych presetów |
| `aeq preset <urządzenie> "<preset>"` | nałóż preset |
| `aeq profile <urządzenie> <plik.txt>` | nałóż profil z pliku (AutoEQ też) |
| `aeq show <urządzenie>` | pokaż aktualne ustawienia |
| `aeq bypass <urządzenie> on` / `off` | wyłącz / włącz efekty |

`<urządzenie>` to fragment nazwy z `aeq list` (np. `Stage`, `Headphones`,
`Speakers`).

Zmiany działają **od razu, bez restartu** — APO obserwuje plik profilu.
Pliki profili leżą w `C:\ProgramData\Audio_EQ\devices\` i można je też
edytować Notatnikiem, np.:

```
Name: Mój profil
Preamp: -4 dB
Graphic: 3 2 1 0 0 0 0 1 2 2
BassBoost: 4 dB 90 Hz
Clarity: 1.5 dB
Width: 1.2
Crossfeed: 0.4
Environment: off
Loudness: off
Limiter: on -1 dB
Filter 1: ON PK Fc 3000 Hz Gain -2 dB Q 1.5
```

## Bluetooth

Usługa „AudioEQ” działa w tle i podpina się pod **każde nowe urządzenie**
(nowe parowanie BT, nowy port USB, aktualizacja sterownika, która skasowała
rejestrację). Jeśli Windows przy ponownym parowaniu nada głośnikowi nowy
identyfikator, profil zostanie **skopiowany** z poprzedniego urządzenia
o tej samej nazwie. Przy pierwszym podłączeniu nowego urządzenia dźwięk
może zniknąć na ~2 s (restart Windows Audio).

## Gdy coś nie działa

* **Brak efektu:** Ustawienia → System → Dźwięk → urządzenie → **Ulepszenia
  dźwięku (Audio enhancements)** musi być włączone („Ustawienia domyślne
  urządzenia”). `aeq attach` ustawia to samo, ale Windows czasem nadpisuje.
* **Spróbuj innego miejsca w torze:**
  `aeq detach "Stage"` a potem `aeq attach "Stage" --slot sfx`
  (albo `--slot efx`).
* **Wszystko cofnąć:** `uninstall.ps1` jako administrator.
