# Plan: Dinamični prag za "High temperature" alarm po OPG-u / uređaju

Cilj: maknuti hardkodirani `temperature > 28` iz Device Profile Alarm Rulesa i učiniti prag
dinamičnim po OPG-u (Customer) ili uređaju (Device) preko server atributa
`temperatureHighThreshold`, tako da promjena jednog OPG-a ne utječe na druge.

> Ovo je čisto ThingsBoard server-side konfiguracija. Firmware (`mqtt_thingsboard.c`) i
> naming `temperatureHighThreshold` se ne diraju.

---

## Kratka preporuka (verdict)

ThingsBoard alarm pravila u Device Profileu nativno podržavaju da prag bude **dinamička
vrijednost iz atributa** s opcijom **"Inherit from owner"**, koja ide hijerarhijom
**device → customer → tenant → default**. To pokriva 6 od 7 zahtjeva bez ijedne linije
Rule Chaina.

Dvije stvari koje native model **ne** rješava izravno:

1. **`- 1` u clear uvjetu** — predikati ne podržavaju aritmetiku nad atributom
   (`atribut minus 1` ne postoji). Rješava se izvedenim atributom
   `temperatureHighThresholdClear`.
2. **Asset sloj u hijerarhiji** — `inherit` ide *owner* lancem (customer/tenant), a asset
   **nije** owner uređaja. Za asset treba Rule Chain.

Pošto je asset *"po mogućnosti"*, **native je primarno rješenje**; Rule Chain varijanta je
na kraju, ako asset sloj stvarno treba.

---

## 1. Model entiteta (gdje "živi" prag)

| Razina | Entitet | Atribut (SERVER_SCOPE) | Tko ga mijenja |
|---|---|---|---|
| Override po uređaju | Device | `temperatureHighThreshold` | tenant admin / napredni customer |
| **Prag po OPG-u** | **Customer** (= OPG) | `temperatureHighThreshold` | customer preko widgeta |
| Globalni default | (ništa) | — | iz alarm pravila: `defaultValue = 28` |

**OPG = Customer.** Pošto je prag per-customer atribut, promjena jednog OPG-a fizički ne
može utjecati na druge — Device Profile ostaje generičan.

---

## 2. Konfiguracija Device Profile alarm pravila (glavni dio)

`Device profiles → otvori zajednički profil → Alarm rules → Add alarm rule`

**Alarm type:** `High temperature`

### Create / trigger uvjet (`temperature > temperatureHighThreshold`)

1. **Add trigger condition** → key filter:
   - Key type: **Time series**, key: `temperature`, value type: **Numeric**
   - Operation: **Greater than**
2. Kod polja vrijednosti prebaci **Value source: Static → Dynamic** i postavi:
   - **Source type:** `Current device`
   - **Source attribute:** `temperatureHighThreshold`
   - **Inherit from owner:** ✅ (uključeno)
   - **Default value:** `28`

> Semantika `Inherit from owner` (potvrđeno u dokumentaciji): ako atribut nije na
> **uređaju**, uzima ga s **customera**; ako ni tamo, s **tenanta**; ako nigdje →
> `Default value` (28). Točno tražena hijerarhija bez asseta.

### Clear uvjet (`temperature <= temperatureHighThreshold - 1`)

1. **Add clear condition** → key filter:
   - Key: `temperature`, Numeric, Operation: **Less or equal**
2. Value source: **Dynamic**:
   - Source type: `Current device`
   - Source attribute: **`temperatureHighThresholdClear`**
   - Inherit from owner: ✅
   - Default value: `27`

Pošto predikat ne zna `prag - 1`, clear se veže na **drugi atribut**
`temperatureHighThresholdClear` (= prag − 1). Kako ga držati u sinkronizaciji bez da
customer unosi dvije brojke → poglavlje 3.

> **Napomena za novije TB verzije (4.x):** UI je nešto drugačiji — prvo dodaš **Argument**
> (entity type: `Current owner` / `Customer` / `Device or Asset`, scope `Server`, key,
> optional default), pa ga u filteru referenciraš kao Dynamic. Koncept je identičan;
> "Current owner" + default zamjenjuje stari "Inherit from owner".

---

## 3. Kako riješiti `- 1` (clear prag) bez dvostrukog unosa

Customer unosi **samo** `temperatureHighThreshold`. Izvedeni
`temperatureHighThresholdClear` neka se računa automatski — tri opcije:

**Opcija A — mali Rule Chain (preporuka, čisto):**
Trigger na promjenu atributa, jedan **Script** node `clear = high - 1`, pa
**Save attributes** node.

```
[Attributes Updated event]
  → filter: contains key "temperatureHighThreshold"
  → script (transform):
      msg.temperatureHighThresholdClear = msg.temperatureHighThreshold - 1; return {msg,...};
  → save attributes (SERVER_SCOPE)
```

**Opcija B — bez Rule Chaina:** widget pri spremanju upiše oba atributa
(clear = high − 1 računaš u widget config/JS). Manje infrastrukture, ali `-1` logika živi
u widgetu.

**Opcija C — bez deadbanda:** clear veži na isti `temperatureHighThreshold` s `<=`.
Najjednostavnije, ali ne poštuje `-1` (alarm titra oko praga). Ne preporuča se.

---

## 4. Dashboard widget za customera

`Dashboard → Add widget → Attributes → "Update server attributes"`
(ili "Attributes card" u edit modu):

- **Datasource entity:** entity alias koji se razrješava na **Current Customer**
  (ili na uređaj, ovisno gdje želiš override)
- **Attribute key:** `temperatureHighThreshold`, scope **SERVER_SCOPE**, editable
- Dashboard dodijeli customeru → svaki OPG vidi i mijenja samo svoju vrijednost.

⚠️ **Permisije (bitno za CE):** customer korisnik u Community Editionu može pisati atribute
na **uređajima/assetima koji su mu dodijeljeni**, ali pisanje atributa na **samom Customer
entitetu** zna biti blokirano. Dvije izlazne strategije:

- **PE:** dodijeli role/permisiju za write na customer atributima → native model radi
  savršeno.
- **CE:** drži prag po OPG-u na **per-OPG Assetu** (npr. asset "Plastenik OPG X") koji je
  customeru dodijeljen — njega smije editirati. Ali tada ulaziš u asset sloj koji native
  `inherit` ne doseže → ide Rule Chain (poglavlje 5).

---

## 5. Asset sloj u hijerarhiji (samo ako treba → Rule Chain)

Native `inherit` ide owner lancem (customer/tenant), a **asset nije owner uređaja**, pa ga
ne vidi. Ako treba puna hijerarhija **device → asset → customer → 28**, riješi to Rule
Chainom koji **razriješi efektivni prag i zapiše ga na uređaj**, a alarm pravilo onda čita
taj jedan atribut.

Skica (originator = device, na **Post telemetry** ili na promjenu izvornih atributa):

```
[Input]
 → Enrichment: "originator attributes"      (device temperatureHighThreshold → metadata)
 → Enrichment: "related entity attributes"  (po relaciji do OPG asseta → njegov prag)
 → Enrichment: "customer attributes"         (customerov prag)
 → Transformation: "script"
       var t = devThr ?? assetThr ?? custThr ?? 28;   // prvi koji postoji
       msg.temperatureHighThresholdResolved = t;
       msg.temperatureHighThresholdClear    = t - 1;
 → Action: "save attributes" (SERVER_SCOPE na device)
```

Zatim u alarm pravilu (poglavlje 2) kao source attribute koristiš
`temperatureHighThresholdResolved` / `...Clear` s **Current device, bez inherita**.

> **Alternativa:** cijelu logiku odraditi u Rule Chainu s **create alarm** / **clear alarm**
> nodovima (script odluči `temp > t` / `temp <= t-1`). Tada dobiješ i asset i `-1` potpuno
> nativno, ali zaobilaziš Device Profile alarm management — biraj ovo samo ako asset sloj i
> centralni `-1` zaista trebaju.

---

## 6. Za power-usere: JSON predikata (export/import Device Profilea)

Ako profil uređuješ kroz export pa import, ovo je oblik dynamic predikata:

```json
// CREATE condition
{
  "key": { "type": "TIME_SERIES", "key": "temperature" },
  "valueType": "NUMERIC",
  "predicate": {
    "type": "NUMERIC",
    "operation": "GREATER",
    "value": {
      "defaultValue": 28,
      "dynamicValue": {
        "sourceType": "CURRENT_DEVICE",
        "sourceAttribute": "temperatureHighThreshold",
        "inherit": true
      }
    }
  }
}

// CLEAR condition: operation "LESS_OR_EQUAL",
// sourceAttribute "temperatureHighThresholdClear", defaultValue 27
```

---

## 7. Provjera / testiranje

1. Postavi customeru `temperatureHighThreshold = 30`, drugom `= 25`.
2. Pošalji telemetriju `temperature = 27`: prvi OPG bez alarma, drugi u alarmu — dokaz
   izolacije.
3. Override na jednom uređaju: `temperatureHighThreshold = 35` na Device razini → taj
   uređaj koristi 35 unatoč customerovih 30.
4. Obriši sve atribute → pada na `defaultValue = 28`.

> Promjena praga djeluje **od sljedeće dolazne telemetrije** (uvjet se evaluira na
> telemetriju, čita atribut u tom trenutku) — nije retroaktivno.

---

## Sažetak odluke

- **Native dynamic value + `inherit`** za device → customer → default (pokriva sve
  must-have zahtjeve).
- **Izvedeni `temperatureHighThresholdClear`** za `-1` deadband.
- **Rule Chain** dodaj **samo** ako treba asset razina ili CE customer self-service preko
  asseta.

---

## Izvori

- [Alarm rules — ThingsBoard CE](https://thingsboard.io/docs/user-guide/alarm-rules/)
- [Device profiles — ThingsBoard CE](https://thingsboard.io/docs/user-guide/device-profiles/)
- [Device profiles — ThingsBoard PE](https://thingsboard.io/docs/pe/user-guide/device-profiles/)
- [GitHub #6303 — tenant/owner attributes for device profile alarm](https://github.com/thingsboard/thingsboard/issues/6303)
