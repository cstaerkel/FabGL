# MicroDOS für TTGO VGA32 1.4

Fork des [FabGL PCEmulators](https://github.com/fdivitto/FabGL/tree/master/examples/VGA/PCEmulator),
Basis `484eeac5`. Ziel ist der klassische ESP32 mit PSRAM auf dem TTGO VGA32 1.4.
Die vorhandene Konfigurationsoberfläche, SD-Laufwerksabbilder, PS/2-Eingabe und
CGA-/Hercules-Modi bleiben die Grundlage.

**Stand:** Firmware für ESP32 erfolgreich gebaut; Gerätelogik, BIOS-ROM und
CPU-Optimierung auf dem Entwicklungsrechner getestet. Bild, Ton, Laufzeit-Speicher
und Geschwindigkeit auf dem echten TTGO sind noch nicht verifiziert.

## Grafik

* VGA/MCGA-Modus **13h: 320×200, 256 Palettenindizes** mit linearem Speicher
  ab `A000:0000`. Das Board gibt RGB222 aus: physisch maximal 64 verschiedene
  Farben gleichzeitig. Die 6-Bit-DAC-Komponenten werden auf je 2 Bit reduziert.
* DAC-Lese-/Schreibregister `3C7h–3C9h`, automatischer Indexüberlauf, PEL-Maske
  `3C6h`, ausgewählte Sequencer-/GC-/Attributregister und BIOS-Palettenfunktionen.
* Standard-VGA-Palette, BIOS-Pixellesen/-schreiben, Textausgabe im Grafikmodus
  durch die vorhandenen BIOS-Routinen und Rückkehr in CGA-Textmodus.
* `AL=93h` erhält beim erneuten Setzen von Modus 13h den Bildspeicher.

Das ist eine **Packed-Pixel-Teilimplementierung**, keine vollständige VGA-Karte.
EGA/VGA-Planarmodi, Modus 11h/12h, Mode X, VGA-Latches, Plane-Masken,
Startadress-Scrolling und exaktes Rastertiming werden nicht unterstützt.
Die BIOS-Erkennung meldet den MCGA-Farbdisplay-Code `0Ch`; auch MCGA-Modus 11h
ist hier ausdrücklich nicht implementiert. Der bestehende BIOS-VSync-Ersatz
bleibt synthetisch.

Der bisherige interne 64-KiB-Videospeicher wird je nach Modus für CGA/Hercules
oder VGA verwendet. Es entsteht kein zweiter großer Framebuffer. Während VGA
aktiv ist, ist der Legacy-Bereich `B0000h–BFFFFh` nicht gleichzeitig verfügbar.

## Audio

AdLib/OPL2 arbeitet an `388h/389h`, zusätzlich über die Sound-Blaster-Aliase
`220h/221h` und `228h/229h`. Die YM3812-Synthese einschließlich Rhythmusmodus
kommt aus dem MIT-lizenzierten `emu8950`. AdLib-Timer für Erkennung werden
anhand der Host-Zeit nachgebildet.

Die Sound-Blaster-Teilimplementierung verwendet **A220 I5 D1** und meldet
DSP-Version 2.01. In DOS:

```dos
SET BLASTER=A220 I5 D1 T3
```

Unterstützt: DSP-Reset/AA-Antwort, Versionsabfrage, direkte 8-Bit-DAC-Ausgabe,
Zeitkonstante, 8-Bit-Mono-DMA (`14h`), Auto-Init (`48h`/`1Ch`), Pause/Fortsetzen,
Auto-Init beenden, Lautsprecher an/aus, IRQ5 und DMA-Kanal 1 einschließlich
64-KiB-Adressüberlauf, Maskierung, Zähler und Auto-Reload.

Nicht implementiert: Aufnahme, komprimiertes ADPCM, Hochgeschwindigkeitsbefehle,
SB-Pro-Stereo, Mixer, SB16/16-Bit-DMA, MPU-401 und OPL3. Spiele, die diese
Funktionen voraussetzen, sind damit nicht kompatibel.

FM und PCM werden mit dem vorhandenen PC-Speaker auf den FabGL-Mono-DAC
(standardmäßig GPIO25) gemischt. Ausgabe standardmäßig mit 16 kHz. Höhere
Gast-Abtastraten werden heruntergerechnet; native SB-44,1-kHz-Qualität wird
nicht erreicht. Für gleichzeitiges FM und PCM gibt es noch keinen Hardware-
Leistungsnachweis.

## Bauen und aufspielen

Benötigt werden Python, PlatformIO Core 6.1.18 sowie für Tests, BIOS und Diagnose
NASM und ein C/C++-Compiler auf dem Entwicklungsrechner. Das Projekt bindet
seine eigene FabGL-Kopie ein. Das Build-Profil pinnt
Espressif32 6.7.0 / Arduino-ESP32 2.0.16; Arduino-ESP32 3.x ist für diese
FabGL-Version nicht vorgesehen.

Im Repository-Stamm:

```sh
python3 -m pip install platformio==6.1.18
pio run -e microdos
pio run -e microdos -t upload --upload-port /dev/cu.DEIN_USB_PORT
pio device monitor --baud 115200 --port /dev/cu.DEIN_USB_PORT
```

Das Profil verwendet 240 MHz, 4-MB-Flash und die Huge-App-Partitionierung.
**`BOARD_HAS_PSRAM` nicht aktivieren:** Der originale Emulator initialisiert und
verwaltet PSRAM selbst. Das Board benötigt trotzdem physisches PSRAM.
SD-Karte, VGA-Monitor, PS/2-Tastatur und ein bootfähiges, legal bezogenes
DOS-Laufwerksabbild werden wie im originalen Emulator benötigt.

Der Build erzeugt `.pio/build/microdos/firmware.bin` (Anwendung, Offset `0x10000`),
`bootloader.bin` und `partitions.bin`. Für eine Erstinstallation die Upload-
Funktion verwenden; die einzelne Anwendung enthält keinen Bootloader.

`python3 tools/package_microdos.py` erstellt nach dem Build ein ZIP mit einem
zusammengefassten Flash-Image, Einzeldateien, DOS-Diagnose und Prüfsummen unter
`.build/`. Das Skript benötigt die Python-Umgebung von PlatformIO/esptool.
Die GitHub-Prüfung stellt dieses Paket ebenfalls als Build-Artefakt bereit.

BIOS nach Änderungen neu erzeugen:

```sh
cd examples/VGA/PCEmulator
sh cbios.sh
```

## Tests

```sh
python3 tests/pcemulator/run.py
python3 tests/pcemulator/run.py --sanitize
nasm -f bin examples/VGA/PCEmulator/diagnostics/microdos.asm -o MICRODOS.COM
```

Die Hosttests prüfen VGA-DAC/Register, DSP-Befehle, DMA/IRQ einschließlich
Auto-Init und Randadressen, tatsächliche OPL2-Samples und den nebenläufigen
Audio-Ringpuffer. Der echte 8086-Interpreter vergleicht den neuen REP-STOS-Pfad
mit dem bisherigen Pfad, einschließlich Wortzugriffen, Rückwärtsrichtung und
Segmentüberlauf. Ein weiterer Test führt das mitgelieferte BIOS-ROM aus und
prüft Boot-Initialisierung, `13h/93h/03h`, DAC-Dienste und Display-Erkennung.
Auch `MICRODOS.COM` wird mit dem echten Interpreter und BIOS ausgeführt;
DOS-Aufrufe, Uhr und IRQ-Zustellung werden im Test ersetzt.
Bei der CPU ist die Alignment-Prüfung ausgenommen, weil der ursprüngliche
Interpreter unaligned Little-Endian-Zugriffe verwendet.

Für den Boardtest `MICRODOS.COM` in das DOS-Laufwerksabbild kopieren und starten.
Erwartet werden ein farbiges Muster, ein kurzer FM-Ton und anschließend ein
PCM-Ton. Nach einer Taste kehrt das Programm in den Textmodus zurück und
meldet den DSP-/DMA1-/IRQ5-Test. Die Meldung bestätigt **keine** hörbare Ausgabe;
Farbmuster und beide Töne müssen am Gerät geprüft werden.

## Performance und Messung

* Modus 13h verwendet interne RAM-Pixel und eine 256-Byte-Farb-Lookup-Tabelle.
  Der Scanline-Interrupt schreibt vier Pixel pro ausgerichtetem DMA-Zugriff.
* Große, vorwärts laufende `REP STOSB/STOSW`-Füllungen nutzen einen optionalen
  Bulk-Callback. Ein 64.000-Byte-Fill benötigt damit einen Callback statt
  64.000. Andere Adapter sowie Rückwärts-/Segmentüberlaufzugriffe behalten
  ihren bisherigen Pfad.
* Unveränderte CGA-Palettenwerte bauen die Lookup-Tabelle nicht erneut auf.
  Bei unveränderter PEL-Maske aktualisiert eine VGA-DAC-Änderung nur einen Eintrag.
* OPL wird am nativen Takt berechnet und auf die Ausgabe abgemittelt. Der teure
  Sinc-Resampler entfällt. Vor dem ersten FM-Key-on entfällt auch die FM-Synthese.
* Der DAC-Interrupt liest ausschließlich vorbereitete Samples aus internem RAM.
  OPL, PSRAM-Zugriffe und Gast-DMA laufen im Emulator-Task. Ein 256-Sample-Ziel
  entspricht etwa 16 ms Puffer bei 16 kHz. Lange Gastoperationen oder SD-Zugriffe
  können trotzdem Unterläufe verursachen; diese werden gezählt.

Der Hostbenchmark gibt einen Vergleich für die Bildschirmfüllung aus. Er ist
**kein ESP32-FPS-/MIPS-Nachweis**. Für einen Vergleich am Board stehen zwei
Profile mit denselben Funktionen zur Verfügung:

```sh
pio run -e microdos-profile -t upload
pio device monitor -b 115200
# Danach identischen DOS-Workload mit dem bisherigen Füllpfad vergleichen:
pio run -e microdos-reference -t upload
```

Sie melden einmal pro Sekunde Interpreter-Schritte, Audio-Unterläufe und freien/
größten internen Speicherblock. REP zählt weiterhin als ein Interpreter-Schritt;
die Zählung ist keine emulierte Taktfrequenz. Belastbare Geschwindigkeit und
Spielkompatibilität erfordern Messungen auf dem TTGO.

## Herkunft und Lizenzen

FabGL und die Erweiterungen stehen unter GPL-3.0-or-later; die ursprünglichen
Copyright-Hinweise bleiben erhalten.

* [emu8950](https://github.com/digital-sound-antiques/emu8950), Commit
  `994824869af571414e75f2f6c17421f9df8e3d20`, Mitsutaka Okazaki, MIT.
  Lokal wurde ein undefinierter Links-Shift eines negativen Werts durch
  Multiplikation ersetzt. `OPL_newWithType` wählt YM3812 vor der Initialisierung
  und vermeidet die für OPL2 unnötigen 512-KiB-Y8950-ADPCM-Allokationsversuche.
  Lizenz unter `src/emu8950/LICENSE`.
* Standardpalette aus [SeaBIOS](https://github.com/coreboot/seabios/blob/28aa46349b97ef0ebf742ae4fb9f9fad03578670/vgasrc/stdvgamodes.c),
  Kevin O'Connor / LGPL VGABios developers, LGPL-3.0-or-later;
  siehe `vgapalette.h` und `LICENSE.palette`.
* [Creative Sound Blaster Hardware Programming Reference](https://ardent-tool.com/sound/Dev_Kit_SB_Series_Hardware_Programming_Ref_DSA0085515.pdf)
  als Referenz für DSP-/DMA-Befehle.
