# Elster eLider (kocioł Galmet KWP 12) → Home Assistant

Rozpracowany protokół magistrali między sterownikiem kotła Elster eLider a jego panelem oraz gotowa konfiguracja ESPHome, która wystawia dane kotła w Home Assistant. **Tylko odczyt.**

> Projekt hobbystyczny, zrobiony we współpracy z Claude AI (Anthropic): pomiary i testy na kotle wykonał człowiek, a w analizie protokołu, kodzie i dokumentacji pomagał Claude.

*English: a hobby project made in collaboration with Claude AI; reverse-engineered RS-485 bus protocol of the ELSTER eLider (Lider PID Dynamic family) solid-fuel boiler controller, tested on a Galmet KWP 12, with a receive-only ESPHome decoder for Home Assistant. 115200 baud, CRC-8/MAXIM, frame format and register map below.*

Sprawdzone na jednym egzemplarzu: Galmet KWP 12, panel „eLider P v1.5/2017”. W innych wersjach numery rejestrów mogą się różnić.

## Do jakich sterowników może pasować

eLider to regulator PID polskiej firmy ZPUE ELSTER z Obłaczkowa koło Wrześni, z rodziny **Lider PID Dynamic**. [Instrukcja Lider PID Dynamic](https://zebiec.pl/wp-content/uploads/2025/08/Lider_2.1.x_10_2017_Zebiec_instrukcja_A5.pdf) używa wprost nazwy „regulator eLider” i ma to samo menu: „[15] Panel zdalny”, kaloryczność opału, korekcję powietrza i te same cztery parametry podtrzymania.

| Sterownik ELSTER | Czy protokół może być podobny |
|---|---|
| eLider z przyciskami po bokach wyświetlacza (Galmet KWP 12, panel „eLider P v1.5/2017”) | **sprawdzone**, opis w tym repozytorium |
| Lider PID Dynamic, np. w kotłach Zębiec | bardzo możliwe: ta sama rodzina, w instrukcji taki sam układ przycisków |
| Expert PID Dynamic, np. [4D w kotłach Galmet](https://sklep.galmet.com.pl/produkt/regulatora_temp_expert_pid_dynamic_4d_bez_okablowania-317) | bardzo możliwe: ten sam producent, a panel wygląda bliźniaczo do sprawdzonego eLidera |
| eLider z [kolorowym ekranem dotykowym](https://sklep.galmet.com.pl/produkt/regulator_kotla_elider_z_dotykowym_wyswietlaczem-621) | nie wiadomo: mimo tej samej nazwy to inny panel, możliwe że z inną płytą |
| Lider Kolor, Lider Mono, Lider Pellets, Luksus Eko PID | nie wiadomo; wersje na pellet mają też inne parametry, więc rejestry mogą się różnić |

Poza pierwszym wierszem to przypuszczenia na podstawie instrukcji i zdjęć, a nie pomiarów. Sama nazwa nie wystarczy, porównaj też oznaczenie na płycie panelu. Najprościej sprawdzić to snifferem w trybie tylko do odbioru: jeśli przy 115200 widać `EA EA EA EA EA 11` i zgadza się CRC-8, format ramki jest ten sam. Znaczenie każdego rejestru porównaj potem z ekranem kotła. Jeśli sprawdzisz inny model, daj znać w issue, także gdy nie działa.

## Bezpieczeństwo

- **Niczego nie nadawaj na magistralę.** Kierunek panel → sterownik nie jest rozpracowany, a zła komenda może rozregulować podawanie paliwa. W ESPHome nie ma `tx_pin`.
- Nie dotykaj listwy 230 V w sterowniku. Panel otwieraj przy wyłączonym zasilaniu.
- Nie zasilaj ESP z +5 V kotła, bo pobór prądu przy Wi-Fi może zresetować sterownik. Użyj osobnego zasilacza.
- Odczyt w Home Assistant nie zastępuje zabezpieczeń kotła. Robisz to na własną odpowiedzialność.

## Podłączenie

W panelu siedzi transceiver RS-485 SN65176B (U3). Jego nóżka 1 (RO) podaje dane sterownik → panel w logice 5 V, więc przed ESP8266 potrzebny jest dzielnik:

```
U3 nóżka 1 (RO, 5 V) ──[ 1 kΩ ]──┬──► D7 (GPIO13), Wemos D1 mini / NodeMCU
                                 [ 2 kΩ ]
GND panelu (np. JP7 GND) ────────┴──► GND
```

![Panel eLider P v1.5/2017 od tyłu: masa na JP7 GND, dane na nóżce 1 układu U3, dzielnik 1 kΩ / 2 kΩ przed ESP](docs/panel-gdzie-lutowac.jpg)

Nóżka 1 jest po stronie paska na obudowie U3. Tuż obok jest pole C34 „+” z napięciem 5 V, uważaj, żeby ich nie zewrzeć.

Zanim wepniesz D7, zmierz napięcie za dzielnikiem: ma być około 3,3 V. **D8 (GPIO15) zostaw niepodłączony**, bo po przełączeniu UART0 trafia tam jego TX.

Sprawdzone miejsca, w których danych nie ma: zaciski „PANEL POKOJOWY” (tylko krótki impuls co ok. 61 s) i złącze JP7 (cisza).

## Uruchomienie

1. Skopiuj `esphome/secrets.example.yaml` jako `esphome/secrets.yaml` i uzupełnij.
2. `esphome run esphome/elider-kociol.yaml`
3. Dodaj urządzenie w Home Assistant (integracja ESPHome).

Sterownik wysyła wartość **tylko wtedy, gdy się zmieni**, więc część encji pojawi się dopiero po jakimś czasie. Ustawienia są zapamiętywane we flashu. Komplet szybciej wymusza opcja „15. Panel zdalny” w menu Instalator.

## Protokół

### Warstwa fizyczna i UART

Panel i sterownik rozmawiają po RS-485 w półdupleksie: jedna para przewodów, nadają na zmianę. Transceiver SN65176B w panelu zamienia to na zwykły UART w logice 5 V.

| Parametr | Wartość |
|---|---|
| Prędkość | 115200 bit/s (bit trwa 8,68 µs) |
| Stan spoczynkowy na RO | wysoki, bez inwersji |
| Kolejność bitów | od najmłodszego (LSB) |
| Znak | 1 bit startu + 8 danych + **dziewiąty bit równy 0** + 1 stopu = 11 bitów, ok. 95,5 µs |
| Odstęp między ramkami | 248–301 ms, zwykle 286 ms |
| Najkrótsza ramka (`N = 0`) | 14 bajtów, ok. 1,3 ms |

**Dziewiąty bit.** To nie jest parzystość, bo nie zależy od danych. Widać to na przebiegu bajtu `EA` (binarnie `11101010`), zmierzonym bez udziału UART:

```
czas [µs]   17       9    9    8    9    26         9          9
poziom      L        H    L    H    L    H          L          H
znaczenie   start+b0 b1   b2   b3   b4   b5 b6 b7   9. bit=0   stop
```

Drugie potwierdzenie daje odbiór w trybie 8O1. Błąd parzystości powinny wtedy zgłaszać dokładnie te bajty, które mają parzystą liczbę jedynek. W zrzutach zgadza się to dla 3416 z 3455 bajtów, a 33 z 39 wyjątków to bajt `00`. Taki format nazywa się „space parity” (8S1) albo 9N1 z dziewiątym bitem 0.

**Jak ustawić odbiornik:**

| Tryb | Wynik |
|---|---|
| 8N1 | nie działa: dziewiąty bit trafia w miejsce bitu stopu i odbiornik się rozjeżdża (z `EA EA EA…` robi się `D4 A9 A9…`) |
| 8O1 | działa; flagę błędu parzystości trzeba **ignorować**, a bajt zachować (tak jest w tym projekcie) |
| 8E1 | powinno działać tak samo, tylko błędy zgłoszą inne bajty (niesprawdzone) |
| 8S1, np. `PARITY_SPACE` w pyserial | powinno odbierać bez błędów (niesprawdzone) |

Poprawność danych sprawdza suma **CRC-8** na końcu ramki (opis niżej), a nie parzystość. Oznaczenia 8O1 czy 8S1 mówią tylko o formacie pojedynczego znaku.

**ESP8266.** Programowy UART gubi bity przy 115200, dlatego używany jest sprzętowy UART0 przełączony (`swap`) na GPIO13 (D7). Skutki:

- port USB nie pokazuje wtedy logów, stąd `logger: baud_rate: 0`; logi są dostępne przez Wi-Fi,
- `swap` dotyczy też nadajnika, który trafiłby na GPIO15 (D8). ESPHome robi to nawet bez `tx_pin`, więc D8 musi zostać wolny. Sniffer otwiera port w trybie samego odbioru,
- parser działa co 20 ms. Przez ten czas przyjdzie najwyżej ok. 210 bajtów, a bufor ma 1024.

**Odpowiedź panelu.** Po 3–6 ms od początku ramki linia RO jest w stanie niskim przez ok. 0,97 ms i UART widzi to jako bajt `00`. Najprawdopodobniej panel wtedy nadaje i wyłącza swój odbiornik, a linię ściąga do masy dzielnik. Ten czas odpowiada ok. 10 bajtom. Żeby odczytać samą odpowiedź, trzeba by podsłuchać linię DI (U3, nóżka 4) albo parę A/B osobnym odbiornikiem RS-485.

### Format ramki

```
EA EA EA EA EA | 11 | LEN | 00 02 01 0B 61 | N | N × (ID, lo, hi) | CRC-8
```

- `N` – liczba rekordów, `LEN = 5 + 3·N`; cała ramka ma `LEN + 9` bajtów. Najczęściej `N = 0`.
- Wartość to int16, little-endian.
- `CRC-8` – wariant CRC-8/MAXIM (Dallas; wielomian 0x31, odbity 0x8C, init 0, xorout 0), liczone od bajtu po `LEN` do ostatniego rekordu. Preambuła, `11` i `LEN` nie wchodzą.

Przykład: `EA EA EA EA EA 11 05 00 02 01 0B 61 00 53`, czyli ramka bez rekordów z CRC `53`.

### Rejestry

| ID | Znaczenie | Skala | Pewność |
|---|---|---|---|
| `70` | temperatura kotła | 0,1 °C | potwierdzone |
| `63` | temperatura CWU | 0,1 °C | potwierdzone |
| `6F` | temperatura rury ślimaka | 0,1 °C | potwierdzone |
| `3F` | zadana kotła | 0,1 °C | potwierdzone |
| `B5` | zadana kotła aktualna (np. podniesiona przy grzaniu CWU) | 0,1 °C | potwierdzone |
| `04` | zadana CWU | 0,1 °C | potwierdzone |
| `05` | histereza CWU | 0,1 °C | potwierdzone |
| `06` | tryb CWU: 1 priorytet; 0 zima, 2 lato | – | 1 potwierdzone, 0 i 2 zakładane |
| `AC` | dmuchawa | 0,1 % | potwierdzone |
| `B9` | podajnik włączony | 0/1 | potwierdzone |
| `76` / `77` | pompa CWU / pompa CO | 0/1 | potwierdzone |
| `BB` | klapa zasobnika otwarta | 0/1 | potwierdzone |
| `B6` | faza: 4 wygaszanie, 5 rozpalanie (podawanie), 6 rozpalanie (dmuchawa), 7 normalna praca | – | 4–7 potwierdzone, 0–3 niewidziane |
| `B8` | 1 podtrzymanie, 0 praca | – | potwierdzone |
| `AE` | moc chwilowa | 0,1 kW | potwierdzone |
| `AF` | moc kotła | 0,1 % | prawie pewne |
| `AD` | możliwe, że moc zadana | 0,1 % | hipoteza |
| `B0` / `B1` | czas podawania / przerwa | 0,1 s | potwierdzone |
| `B2` | średnie spalanie z 24 h | 0,1 kg | potwierdzone |
| `B4` | godziny od rozpalenia, zatrzymuje się na 24 | 1 h | prawie pewne |
| `21` | maksymalna moc kotła | 1 % | potwierdzone |
| `78` | kaloryczność opału | 0,1 kWh/kg | potwierdzone |
| `4C` | wydajność podajnika | 0,1 kg/h | potwierdzone |
| `44` | korekcja powietrza | 1 % | potwierdzone |
| `0C` | podtrzymanie: przerwa | 1 min | potwierdzone |
| `0D` | podtrzymanie: czas podawania | 0,1 s | potwierdzone |
| `1B` / `1C` | podtrzymanie: czas / moc nadmuchu | 1 s / 1 % | potwierdzone |
| `AB` | moc dmuchawy przy rozpalaniu | 1 % | prawdopodobne |
| `60` / `61` | zegar: minuta / godzina | 1 | potwierdzone |
| `BF` / `BE` / `BD` | dzień / miesiąc / rok | 1 | potwierdzone |
| `62` | dzień tygodnia | 1 | zakładane |
| `48` | ślimak: temperatura przegrzania | 0,1 °C | potwierdzone |
| `49` | ślimak: czas podawania po przegrzaniu | 1 s | potwierdzone |
| `4B` | ślimak: temperatura pożaru | 0,1 °C | potwierdzone |
| `B3` | idzie za czasem podawania `B0`, może wielkość dawki | – | znaczenie nieznane |
| `46` | nieznane | – | – |

Uwaga do `B3`: podczas pracy to część całkowita z 1,94 × `B0` w sekundach (zgadza się w 98 % z 4873 próbek), poza pracą 0. Jeden wcześniejszy odczyt nie pasuje, więc mnożnik może zależeć od ustawień kotła.

Uwaga do `B2`: u mnie sterownik zaniża spalanie około dwukrotnie względem faktycznie zasypanego opału.

### Szukanie nieznanych rejestrów

Encja „Ostatnia zmiana (ID = wartość)” pokazuje tylko ID, których konfiguracja nie zna. Zmień jedno ustawienie na panelu i zobacz, co się pojawi. Tak znalazły się `48`, `49` i `4B`. „Ramki pominięte (inna budowa)” i „Pominięta ramka” zgłaszają ramki o innym formacie niż opisany wyżej.

## Zawartość

- `esphome/` – konfiguracja docelowa
- `docs/` – zdjęcie panelu z miejscami lutowania
- `sniffer/` – podsłuch przez Wi-Fi dla ESP8266 (Arduino): `h115200` zrzut HEX, `d` dekoder
- `dumps/` – prawdziwe zrzuty z magistrali
- `tools/decode.py` – dekoder zrzutów z kontrolą CRC: `python tools/decode.py dumps/u3-hw-60s.txt`

## Zmiany

**2026-12-31**

- Zdjęcie panelu z opisem, gdzie się wlutować.
- Nowe rejestry `48`, `49` i `4B` (zabezpieczenie ślimaka) i ich encje.
- „Ostatnia zmiana” pokazuje tylko nieznane ID, kilka naraz, najwyżej co 10 s. Wcześniej zmiany z tej samej chwili się nadpisywały.
- Nowe encje: „Ramki pominięte (inna budowa)” i „Pominięta ramka”.
- Encja „eLider B3” nazywa się teraz „Czas podawania B3”. Po aktualizacji sprawdź, czy nie używasz starej w automatyzacjach.

**2026-12-22** – pierwsza wersja.

## Licencja

Kod, dokumentacja i zrzuty są na licencji [MIT](LICENSE): można ich używać i je zmieniać, z zachowaniem informacji o autorze, bez żadnej gwarancji.

Repozytorium nie zawiera cudzego kodu ani firmware'u kotła. Przy kompilacji pobierane są osobne projekty z własnymi licencjami, m.in. [ESPHome](https://github.com/esphome/esphome/blob/dev/LICENSE) (MIT, a część C++ GPLv3) i [rdzeń Arduino dla ESP8266](https://github.com/esp8266/Arduino/blob/master/LICENSE) (LGPL 2.1). Jeśli rozpowszechniasz gotowy plik `.bin`, obowiązują cię także ich warunki.

Galmet, Elster, eLider, Home Assistant, ESPHome i Claude to nazwy należące do ich właścicieli. Projekt jest niezależny i niepowiązany z tymi firmami. Protokół opisano na podstawie obserwacji własnego urządzenia, żeby połączyć je z Home Assistant.

## Współpraca

Masz inną wersję eLidera albo znasz brakujące rejestry? Załóż issue.
