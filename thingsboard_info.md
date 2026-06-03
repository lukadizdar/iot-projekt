# ThingsBoard dokumentacija za web aplikaciju

Ovaj dokument opisuje ThingsBoard dio IoT projekta za plastenike/OPG-ove. Namijenjen je članu tima koji izrađuje web aplikaciju preko koje se OPG-ovi mogu prijaviti svojim e-mailom, pregledavati senzore, uređivati podatke o vlastitim plastenicima i namještati pragove alarma za temperaturu i vlagu.

> Napomena: dokument je napravljen prema dostupnim screenshotovima ThingsBoard UI-ja i prema `AGENTS.md` iz firmware dijela projekta. Ako se u ThingsBoardu nešto naknadno promijeni, UI/REST API treba tretirati kao izvor istine.

---

## 1. Osnovne informacije o instanci

- ThingsBoard je pokrenut na intranet adresi: `http://161.53.133.253:8080`
- Na screenshotovima je vidljiv ThingsBoard `v3.9.1`.
- Administratorski korisnik vidljiv u UI-ju: `luka.dizdar@fer.hr`
- Trenutni tenant ima:
  - 4 uređaja (`Devices`)
  - 4 plastenika kao assete (`Assets`)
  - 3 customera (`Public`, `OPG Okuje`, `OPG Macenić`)
  - 4 dashboarda (`plastenik01`, `plastenik02`, `plastenik03`, `plastenik04`)

Za web aplikaciju ne bi trebalo koristiti tenant-admin račun direktno u browseru. Bolji model je:

1. U ThingsBoardu napraviti customer-user račune za pojedine OPG-ove.
2. Web aplikacija ih prijavljuje preko ThingsBoard REST API-ja ili vlastitog backend proxyja.
3. Backend/web app dohvaća samo assete, deviceove, telemetriju i atribute koji pripadaju customeru tog korisnika.

---

## 2. Trenutni model podataka u ThingsBoardu

Projekt koristi standardne ThingsBoard entitete:

| Entitet | Značenje u projektu | Primjeri |
|---|---|---|
| `Customer` | OPG / vlasnik plastenika | `OPG Macenić`, `OPG Okuje` |
| `Asset` | Plastenik | `Plastenik 01`, `Plastenik 02`, `Plastenik 03`, `Plastenik 04` |
| `Device` | ESP32 senzor u plasteniku | `ESP32_3C0F02C9D438`, `ESP32_FC0120C7C9E4` |
| `Dashboard` | ThingsBoard dashboard za prikaz jednog plastenika | `plastenik01`, `plastenik02`, ... |
| `Device profile` | Profil ESP32 uređaja, provisioning i alarmi | `ESP32 Plastenik Kontroler` |

Logika je zamišljena ovako:

```text
Customer / OPG
  └── Asset / Plastenik
        └── Device / ESP32 senzor
              ├── telemetry: temperature, humidity, lux
              ├── server attributes: alarmni pragovi
              └── shared attributes: LED/alarm state i runtime postavke
```

Važno: svaki fizički ESP32 treba biti zaseban ThingsBoard device. Ne koristiti isti access token za više plastenika.

---

## 3. Trenutni customeri / OPG-ovi

### OPG Macenić

- Customer: `OPG Macenić`
- Lokacija iz customer details:
  - država: `Croatia`
  - grad: `Mraclin`
  - županija/općina: `Velika Gorica`
  - poštanski broj: `10410`
- Opis iz UI-ja:
  - `Obiteljski OPG namijenjen sadnji, uzgoju i prodaji cvijeća. Koristi senzore za temperaturu, vlagu i svjetlost.`
- Ovaj OPG ima stvarne, aktivne ESP32 senzore.

### OPG Okuje

- Customer: `OPG Okuje`
- Lokacija iz liste:
  - država: `Croatia`
  - grad: `Okuje`
- Za sada ima virtualne/inaktivne uređaje.

### Public

- Postoji defaultni/public customer.
- Za web aplikaciju ga vjerojatno treba ignorirati osim ako se naknadno ne koristi za javne demo prikaze.

---

## 4. Trenutni plastenici / assets

Plastenici su modelirani kao ThingsBoard `Assets` profila `Plastenik`.

| Asset | Customer / OPG | Poznati atributi |
|---|---|---|
| `Plastenik 01` | `OPG Macenić` | `Kultura=Rajčica`, `Lokacija=Mraclin`, `Površina=100` |
| `Plastenik 02` | `OPG Macenić` | `Kultura=Luk`, `Lokacija=Mraclin`, `Površina=120` |
| `Plastenik 03` | `OPG Okuje` | nije prikazano na screenshotovima |
| `Plastenik 04` | `OPG Okuje` | nije prikazano na screenshotovima |

Atributi plastenika su ThingsBoard server attributes na assetu. Web aplikacija ih treba uređivati na assetu, ne na deviceu.

Preporučena imena polja u web aplikaciji:

| UI label | ThingsBoard key | Tip |
|---|---|---|
| Kultura | `Kultura` | string |
| Lokacija | `Lokacija` | string |
| Površina | `Površina` | number/string, trenutno broj |

Kod u web aplikaciji neka bude spreman i na hrvatska imena keyeva s dijakritikom (`Površina`) jer su tako trenutno spremljeni u ThingsBoardu.

---

## 5. Trenutni uređaji / devices

Svi uređaji koriste device profile `ESP32 Plastenik Kontroler`.

| Device | Customer | Stanje | Napomena |
|---|---|---|---|
| `ESP32_3C0F02C9D438` | `OPG Macenić` | Active | stvarni ESP32; vidi se telemetrija i dashboard `plastenik01` |
| `ESP32_FC0120C7C9E4` | `OPG Macenić` | Active | stvarni ESP32 |
| `ESP32_VIRTUAL_06432A8E052BC` | `OPG Okuje` | Inactive | virtualni / placeholder |
| `ESP32_VIRTUAL_6432A8E052BC` | `OPG Okuje` | Inactive | virtualni / placeholder |

Za `ESP32_3C0F02C9D438` su na screenshotu vidljive zadnje vrijednosti telemetrije:

| Key | Vrijednost |
|---|---:|
| `temperature` | `26.66` |
| `humidity` | `48.52` |
| `lux` | `172.2` |

Na dashboardu za `plastenik01` prikazuje se približno:

- temperatura: `26.6 °C`
- vlaga: `49 %`
- osvijetljenost: oko `157 lx` do `172 lx`, ovisno o trenutku očitanja

---

## 6. Firmware integracija koju ThingsBoard očekuje

Firmware šalje podatke na ThingsBoard preko MQTT-a.

### MQTT broker i topic

- Broker URI se postavlja u firmware `menuconfig` kroz `THINGSBOARD_MQTT_BROKER_URI`.
- Standardni MQTT topic za telemetriju:

```text
v1/devices/me/telemetry
```

- MQTT username je ThingsBoard access token uređaja.
- Password je prazan.

### Telemetrija koju šalje ESP32

ESP32 šalje JSON:

```json
{
  "temperature": 23.04,
  "humidity": 42.91,
  "lux": 118.40
}
```

`lux` se šalje samo ako APDS-9960 senzor svjetla uspješno očita vrijednost. Temperatura i vlaga dolaze sa SHTC3 senzora.

### Client attributes koje firmware šalje

Na MQTT connect firmware šalje client attributes na:

```text
v1/devices/me/attributes
```

Primjeri keyeva:

- `device_model`
- `mac_address`
- `wifi_ssid`
- `sensor_type`
- `firmware`

### Shared attributes koje firmware čita

Firmware na connect traži shared attributes preko:

```text
v1/devices/me/attributes/request/1
```

Trenutno traži barem:

```text
telemetry_interval_s,led_alarm,humidity_alarm
```

Značenje:

| Key | Scope | Značenje |
|---|---|---|
| `telemetry_interval_s` | shared attribute | period slanja/čitanja telemetrije u sekundama |
| `led_alarm` | shared attribute | `true` kada je aktivan alarm temperature |
| `humidity_alarm` | shared attribute | `true` kada je aktivan alarm vlage |

`led_alarm` i `humidity_alarm` ne namješta web aplikacija direktno. Njih postavljaju ThingsBoard rule chainovi na temelju alarma.

### RPC metode koje firmware podržava

Firmware sluša:

```text
v1/devices/me/rpc/request/+
```

Podržane metode:

| RPC metoda | Značenje |
|---|---|
| `getTelemetryInterval` | vraća trenutni period slanja telemetrije |
| `setTelemetryInterval` | mijenja period slanja telemetrije; prima `telemetry_interval_s`; dozvoljeno `5` do `3600` sekundi |

Za web aplikaciju je jednostavnije mijenjati `telemetry_interval_s` kao shared attribute preko REST API-ja, ali ako želite odmah gurnuti promjenu deviceu, može se koristiti i RPC.

---

## 7. Device profile: `ESP32 Plastenik Kontroler`

Device profile se zove:

```text
ESP32 Plastenik Kontroler
```

Profil ima uključene:

1. alarm rules
2. device provisioning
3. transport konfiguraciju za MQTT

### Provisioning

U profilu je uključeno:

```text
Provision strategy: Allow to create new devices
```

Na screenshotu su vidljivi provisioning key i secret. To su osjetljive vrijednosti i ne bi ih trebalo hardcodati u frontend repozitorij. Držati ih samo u firmware konfiguraciji / backend secretima.

```text
Provision device key:    <REDACTED — see firmware menuconfig / backend secrets>
Provision device secret: <REDACTED — see firmware menuconfig / backend secrets>
```

> Provisioning key/secret su namjerno izostavljeni iz ovog dokumenta. Drže se samo u firmware `menuconfig` konfiguraciji i/ili backend secretima, nikad u repou ili frontendu.

Ako se key/secret promijene u ThingsBoardu, treba ih ažurirati u `menuconfig` firmware projekta prije flashanja novih uređaja.

---

## 8. Alarmi i pragovi

Alarmi su server-side u ThingsBoardu. Firmware ne odlučuje sam je li temperatura ili vlaga u alarmu; firmware samo prikazuje stanje alarma preko RGB LED-ice.

### Alarm temperature: `High temperature`

U device profilu postoji alarm rule:

```text
Alarm type: High temperature
Severity: Warning
Condition: temperature > current device temperatureHighThreshold
Clear condition: temperature <= current device temperatureHighThresholdClear / prag za clear
```

U praksi se koristi server attribute na deviceu:

```text
temperatureHighThreshold
```

Na stvarnom deviceu `ESP32_3C0F02C9D438` trenutno je vidljivo:

```text
temperatureHighThreshold = 30
```

U `AGENTS.md` je opisano da je zamišljeno nasljeđivanje praga: device override → customer/OPG default → tenant default. Tako se za jedan device može postaviti posebni prag, a za cijeli OPG defaultni prag.

### Alarm vlage: `Bad humidity`

U device profilu postoji i alarm rule `Bad humidity`.

Na deviceu `ESP32_3C0F02C9D438` su vidljivi server attributes:

```text
humidityThresholdLow  = 45
humidityThresholdHigh = 60
```

Logika je da se alarm aktivira kada je vlaga izvan dopuštenog raspona, npr.:

```text
humidity < humidityThresholdLow
ili
humidity > humidityThresholdHigh
```

A clear se događa kada se vlaga vrati u dopušten raspon.

### Web aplikacija treba omogućiti uređivanje ovih pragova

Za svaki plastenik / device web aplikacija treba moći prikazati i spremiti:

| UI label | ThingsBoard key | Entitet | Scope | Tip |
|---|---|---|---|---|
| Gornji prag temperature | `temperatureHighThreshold` | Device | server attributes | number |
| Donji prag vlage | `humidityThresholdLow` | Device | server attributes | number |
| Gornji prag vlage | `humidityThresholdHigh` | Device | server attributes | number |

Opcionalno, ako postoji clear threshold za temperaturu:

| UI label | ThingsBoard key | Entitet | Scope | Tip |
|---|---|---|---|---|
| Clear prag temperature | `temperatureHighThresholdClear` | Device/Customer | server attributes | number |

Ako clear prag nije eksplicitno spremljen, može se u rule chainu/profilu koristiti vrijednost `temperatureHighThreshold - 1`, ali to treba provjeriti u trenutnoj konfiguraciji.

---

## 9. Rule chainovi

Na screenshotu je otvoren `Root Rule Chain (Root)`. Rule chain je glavni dio koji obrađuje poruke s uređaja i alarme.

Vidljivi tok:

```text
Input
  → Device Profile Node
  → Message Type Switch
      ├── Post attributes → Save Client Attributes
      ├── Post telemetry  → Save Timeseries
      ├── RPC Request from Device → Log RPC from Device
      ├── RPC Request to Device   → RPC Call Request
      └── Other → Log Other
```

Za alarme je vidljiv dio:

```text
Device Profile Node
  ├── Alarm Created / Alarm Updated
  │     → Switch Create
  │          ├── Humidity    → script: humidity_alarm = true  → Save humidity_alarm
  │          └── Temperature → script: led_alarm = true       → Save led_alarm (shared attribute)
  │
  └── Alarm Cleared
        → Switch Clear
             ├── Humidity    → script: humidity_alarm = false → Save humidity_alarm
             └── Temperature → script: led_alarm = false      → Save led_alarm (shared attribute)
```

Značenje:

- Device Profile Node stvara/čisti ThingsBoard alarme prema alarm rules u device profilu.
- Rule chain pretvara alarm događaje u shared attributes koje uređaj razumije.
- Za temperaturu se koristi `led_alarm`.
- Za vlagu se koristi `humidity_alarm`.
- Firmware primi promjenu shared attributea i promijeni RGB LED boju.

RGB LED logika na uređaju:

| Stanje | Boja |
|---|---|
| Nema Wi-Fi | žuto blinkanje |
| Wi-Fi postoji, ali ThingsBoard nije spojen | žuto stalno |
| Sve OK | zeleno |
| Temperaturni alarm | crveno |
| Alarm vlage | plavo |
| Oba alarma | ljubičasto |

Za web aplikaciju rule chain uglavnom ne treba dirati. Web aplikacija treba samo mijenjati server attributes pragova; ThingsBoard alarm rules i rule chainovi dalje automatski rade svoj posao.

---

## 10. Dashboardi

Postoje 4 dashboarda:

| Dashboard | Assigned to customer |
|---|---|
| `plastenik01` | `OPG Macenić` |
| `plastenik02` | `OPG Macenić` |
| `plastenik03` | `OPG Okuje` |
| `plastenik04` | `OPG Okuje` |

Dashboard `plastenik01` trenutno prikazuje:

- line chart za `temperature` i `humidity`
- karticu za `humidity`
- karticu za `Temperature`
- karticu za `Illuminance` / `lux`
- tablicu alarma
- OpenStreetMap marker s lokacijom senzora/plastenika

Za vlastitu web aplikaciju dashboardi nisu nužno potrebni, ali su dobar referentni prikaz što korisnik treba vidjeti.

---

## 11. REST API smjernice za web aplikaciju

ThingsBoard ima REST API. Web aplikacija može raditi na dva načina:

1. **Frontend direktno zove ThingsBoard API** nakon login-a.
2. **Vlastiti backend zove ThingsBoard API**, a frontend priča samo s backendom.

Preporuka za projekt: koristiti vlastiti backend proxy, jer se tako lakše sakriju tenant-admin tokeni i ograniče dozvole.

### Login

Standardni login prema ThingsBoardu:

```http
POST /api/auth/login
Content-Type: application/json

{
  "username": "user@example.com",
  "password": "password"
}
```

Odgovor sadrži JWT token. Taj token se dalje šalje kao:

```http
Authorization: Bearer <jwt_token>
```

### Dohvat trenutnog korisnika

```http
GET /api/auth/user
Authorization: Bearer <jwt_token>
```

Ovo služi da web aplikacija zna tko je prijavljen i kojem customeru pripada.

### Dohvat customera

Za tenant-admin/backend scenarij:

```http
GET /api/customers?pageSize=100&page=0
Authorization: Bearer <jwt_token>
```

### Dohvat asseta/plastenika jednog customera

```http
GET /api/customer/{customerId}/assets?pageSize=100&page=0
Authorization: Bearer <jwt_token>
```

Ako endpoint vrati i druge assete, filtrirati po asset profilu/nazivu `Plastenik`.

### Dohvat deviceova jednog customera

```http
GET /api/customer/{customerId}/devices?pageSize=100&page=0
Authorization: Bearer <jwt_token>
```

### Dohvat atributa asseta/plastenika

Server attributes asseta:

```http
GET /api/plugins/telemetry/ASSET/{assetId}/values/attributes/SERVER_SCOPE
Authorization: Bearer <jwt_token>
```

Ako treba samo nekoliko keyeva:

```http
GET /api/plugins/telemetry/ASSET/{assetId}/values/attributes/SERVER_SCOPE?keys=Kultura,Lokacija,Površina
Authorization: Bearer <jwt_token>
```

### Spremanje atributa asseta/plastenika

```http
POST /api/plugins/telemetry/ASSET/{assetId}/SERVER_SCOPE
Authorization: Bearer <jwt_token>
Content-Type: application/json

{
  "Kultura": "Rajčica",
  "Lokacija": "Mraclin",
  "Površina": 100
}
```

### Dohvat alarmnih pragova devicea

```http
GET /api/plugins/telemetry/DEVICE/{deviceId}/values/attributes/SERVER_SCOPE?keys=temperatureHighThreshold,humidityThresholdLow,humidityThresholdHigh
Authorization: Bearer <jwt_token>
```

### Spremanje alarmnih pragova devicea

```http
POST /api/plugins/telemetry/DEVICE/{deviceId}/SERVER_SCOPE
Authorization: Bearer <jwt_token>
Content-Type: application/json

{
  "temperatureHighThreshold": 30,
  "humidityThresholdLow": 45,
  "humidityThresholdHigh": 60
}
```

### Dohvat zadnje telemetrije

```http
GET /api/plugins/telemetry/DEVICE/{deviceId}/values/timeseries?keys=temperature,humidity,lux
Authorization: Bearer <jwt_token>
```

### Dohvat telemetrije kroz vremenski interval

```http
GET /api/plugins/telemetry/DEVICE/{deviceId}/values/timeseries?keys=temperature,humidity,lux&startTs={unix_ms_start}&endTs={unix_ms_end}&interval=60000&agg=AVG
Authorization: Bearer <jwt_token>
```

`startTs` i `endTs` su Unix timestampovi u milisekundama.

### Spremanje shared attributea za period telemetrije

Ako web aplikacija želi omogućiti korisniku promjenu intervala slanja:

```http
POST /api/plugins/telemetry/DEVICE/{deviceId}/SHARED_SCOPE
Authorization: Bearer <jwt_token>
Content-Type: application/json

{
  "telemetry_interval_s": 10
}
```

Napomena: firmware ograničava vrijednost na `5` do `3600` sekundi.

---

## 12. Kako povezati plastenik i device u web aplikaciji

U ThingsBoardu bi trebao postojati relation između asseta/plastenika i devicea. Web aplikacija treba koristiti relatione da zna koji device pripada kojem plasteniku.

Tipičan tok:

1. Nakon login-a saznati `customerId`.
2. Dohvatiti assete tog customera.
3. Za svaki asset/plastenik dohvatiti njegove relatione.
4. Iz relationa pronaći child device.
5. Za taj device dohvatiti telemetriju i alarmne pragove.

Primjer API poziva za relatione:

```http
GET /api/relations?fromId={assetId}&fromType=ASSET
Authorization: Bearer <jwt_token>
```

Očekivano je da relation vodi s `ASSET` na `DEVICE`. Ako se u UI-ju koristi drugačiji direction/type, treba prilagoditi query.

Preporučeni frontend model:

```ts
type Greenhouse = {
  assetId: string;
  name: string;
  customerId: string;
  attributes: {
    Kultura?: string;
    Lokacija?: string;
    Površina?: number;
  };
  device?: {
    deviceId: string;
    name: string;
    active: boolean;
    latestTelemetry?: {
      temperature?: number;
      humidity?: number;
      lux?: number;
    };
    thresholds?: {
      temperatureHighThreshold?: number;
      humidityThresholdLow?: number;
      humidityThresholdHigh?: number;
    };
  };
};
```

---

## 13. Što korisnik OPG-a smije mijenjati

Web aplikacija treba ograničiti editiranje samo na entitete vlastitog OPG-a.

Korisnik smije:

- vidjeti svoje plastenike
- vidjeti zadnju i povijesnu telemetriju svojih deviceova
- uređivati atribute svojih plastenika:
  - `Kultura`
  - `Lokacija`
  - `Površina`
- uređivati alarmne pragove svojih deviceova:
  - `temperatureHighThreshold`
  - `humidityThresholdLow`
  - `humidityThresholdHigh`
- opcionalno mijenjati `telemetry_interval_s`

Korisnik ne bi smio:

- vidjeti plastenike drugog OPG-a
- mijenjati ThingsBoard rule chainove
- mijenjati device profile
- vidjeti provisioning secret/key
- brisati uređaje ili assete
- mijenjati ownership/assignment entiteta

---

## 14. Minimalni ekran web aplikacije

Za svaki OPG korisnik bi trebao vidjeti listu svojih plastenika.

Za svaki plastenik prikazati:

- naziv plastenika
- kultura
- lokacija
- površina
- zadnja temperatura
- zadnja vlaga
- zadnja osvijetljenost
- status devicea: active/inactive ili zadnji update time
- trenutni prag temperature
- donji/gornji prag vlage
- aktivne alarme ako postoje

Forma za edit:

```text
Plastenik
- Kultura: [Rajčica]
- Lokacija: [Mraclin]
- Površina: [100]

Alarmi
- Temperatura alarm ako je temperatura veća od: [30] °C
- Vlaga alarm ako je vlaga manja od: [45] %
- Vlaga alarm ako je vlaga veća od: [60] %

[Spremi]
```

Nakon spremanja:

1. Atribute plastenika poslati na `ASSET/{assetId}/SERVER_SCOPE`.
2. Pragove poslati na `DEVICE/{deviceId}/SERVER_SCOPE`.
3. Ponovno dohvatiti atribute da se potvrdi da su spremljeni.

---

## 15. Korisne provjere za debug

Ako web app promijeni prag, a alarm/LED ne radi:

1. Provjeriti je li promjena spremljena na `DEVICE` server attributes, a ne na asset.
2. Provjeriti je li key točno nazvan, npr. `temperatureHighThreshold`.
3. Provjeriti Device Profile alarm rules.
4. Provjeriti Root Rule Chain:
   - alarm created/updated mora postaviti `led_alarm=true` ili `humidity_alarm=true`
   - alarm cleared mora postaviti `led_alarm=false` ili `humidity_alarm=false`
5. Provjeriti u device attributes je li shared attribute stvarno promijenjen.
6. Provjeriti log firmwarea prima li `led_alarm` / `humidity_alarm`.

Ako telemetrija ne dolazi:

1. Provjeriti je li device active u ThingsBoardu.
2. Provjeriti access token / provisioning.
3. Provjeriti Wi-Fi i MQTT broker URI u firmwareu.
4. Provjeriti ThingsBoard latest telemetry tab.

Ako OPG vidi tuđe plastenike:

1. Provjeriti assignment asseta, deviceova i dashboarda na customer.
2. Provjeriti koristi li web aplikacija customer-user JWT, a ne tenant-admin JWT.
3. Ako se koristi backend s tenant-admin tokenom, obavezno ručno filtrirati po `customerId`.

---

## 16. Sažetak za implementaciju web aplikacije

Najvažnije za web aplikaciju:

1. Login preko ThingsBoard API-ja ili preko vlastitog backend proxyja.
2. Dohvatiti customer trenutnog korisnika.
3. Dohvatiti plastenike (`Assets`) tog customera.
4. Za svaki plastenik naći povezani `Device`.
5. Sa devicea dohvatiti:
   - latest telemetry: `temperature`, `humidity`, `lux`
   - server attributes: `temperatureHighThreshold`, `humidityThresholdLow`, `humidityThresholdHigh`
6. S asseta dohvatiti i uređivati:
   - `Kultura`
   - `Lokacija`
   - `Površina`
7. Pragove alarma spremati kao server attributes na device.
8. Ne dirati rule chainove iz web aplikacije; oni već pretvaraju alarm events u `led_alarm` i `humidity_alarm` shared attributes za ESP32 LED.

---

## 17. Screenshotovi iz kojih je rekonstruirana konfiguracija

U razgovoru su priloženi screenshotovi sljedećih ThingsBoard stranica:

- Home overview
- Dashboards list
- Dashboard `plastenik01`
- Devices list
- Device `ESP32_3C0F02C9D438` attributes
- Device `ESP32_3C0F02C9D438` latest telemetry
- Assets list
- Asset `Plastenik 01` attributes
- Asset `Plastenik 02` attributes
- Device profile `ESP32 Plastenik Kontroler` alarm rules
- Device profile provisioning tab
- Customers list
- Customer `OPG Macenić` details
- Root Rule Chain
