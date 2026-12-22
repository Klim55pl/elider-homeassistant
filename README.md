# Elster eLider (kocioł Galmet KWP 12) → Home Assistant

Rozpracowany protokół magistrali między sterownikiem kotła Elster eLider a jego panelem oraz gotowa konfiguracja ESPHome, która wystawia dane kotła w Home Assistant. **Tylko odczyt.**

*English: reverse-engineered RS-485 bus protocol of the Elster eLider pellet/coal boiler controller (Galmet KWP 12), with a receive-only ESPHome decoder for Home Assistant. 115200 baud, CRC-8/MAXIM, frame format and register map below.*

Sprawdzone na jednym egzemplarzu: Galmet KWP 12, panel „eLider P v1.5/2017”. W innych wersjach numery rejestrów mogą się różnić. Projekt nie jest związany z firmami Galmet ani Elster.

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

Zanim wepniesz D7, zmierz napięcie za dzielnikiem: ma być około 3,3 V. **D8 (GPIO15) zostaw niepodłączony**, bo po przełączeniu UART0 trafia tam jego TX.

Sprawdzone miejsca, w których danych nie ma: zaciski „PANEL POKOJOWY” (tylko krótki impuls co ok. 61 s) i złącze JP7 (cisza).

## Uruchomienie

1. Skopiuj `esphome/secrets.example.yaml` jako `esphome/secrets.yaml` i uzupełnij.
2. `esphome run esphome/elider-kociol.yaml`
3. Dodaj urządzenie w Home Assistant (integracja ESPHome).

Sterownik wysyła wartość **tylko wtedy, gdy się zmieni**, więc część encji pojawi się dopiero po jakimś czasie. Ustawienia są zapamiętywane we flashu. Komplet szybciej wymusza opcja „15. Panel zdalny” w menu Instalator.

## Protokół

115200 bit/s, 8 bitów danych, dziewiąty bit zawsze 0. Odbiór w trybie 8O1 działa, ale bajty o parzystej liczbie jedynek zgłaszają błąd parzystości, który trzeba zignorować. Ramka przychodzi co ok. 280 ms, a panel odpowiada po ok. 3 ms (na RO tej odpowiedzi nie widać).

```
EA EA EA EA EA | 11 | LEN | 00 02 01 0B 61 | N | N × (ID, lo, hi) | CRC
```

- `N` – liczba rekordów, `LEN = 5 + 3·N`; cała ramka ma `LEN + 9` bajtów. Najczęściej `N = 0`.
- Wartość to int16, little-endian.
- `CRC` – CRC-8/MAXIM (Dallas; wielomian 0x31, odbity 0x8C, init 0, xorout 0), liczone od bajtu po `LEN` do ostatniego rekordu. Preambuła, `11` i `LEN` nie wchodzą.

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
| `46`, `B3` | nieznane | – | – |

Uwaga do `B2`: u mnie sterownik zaniża spalanie około dwukrotnie względem faktycznie zasypanego opału.

## Zawartość

- `esphome/` – konfiguracja docelowa
- `sniffer/` – podsłuch przez Wi-Fi dla ESP8266 (Arduino): `h115200` zrzut HEX, `d` dekoder
- `dumps/` – prawdziwe zrzuty z magistrali
- `tools/decode.py` – dekoder zrzutów z kontrolą CRC: `python tools/decode.py dumps/u3-hw-60s.txt`

Masz inną wersję eLidera albo znasz brakujące rejestry? Załóż issue.
