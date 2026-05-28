================================================================================
ZADATAK ZA CLAUDE CODE: IMPLEMENTACIJA THINGSBOARD MQTT AUTOMATSKOG PROVIZIONIRANJA
================================================================================

Kontekst:
Razvijamo IoT projekt koristeći ESP-IDF (C jezik) i ESP32 mikrokontrolere.
Trenutno ručno generiramo Access Tokene unutar ThingsBoard sučelja i ručno ih 
upisujemo u SDK Kconfig za svaki pojedini uređaj. Ovaj pristup nije skalabilan 
i krši principe dobre IoT arhitekture.

Cilj:
Implementirati ThingsBoard "Device Provisioning" (provizioniranje uređaja) tako da 
se svaki ESP32 uređaj može automatski registrirati prilikom svog prvog pokretanja, 
preuzeti automatski generirani Access Token, spremiti ga u flash memoriju i 
koristiti ga za sva buduća slanja telemetrije.

--------------------------------------------------------------------------------
TEHNIČKI ZAHTJEVI I LOGIKA RADA
--------------------------------------------------------------------------------

1. Jedinstvena identifikacija uređaja (MAC adresa)
   - Uređaj mora programski pročitati svoju tvorničku MAC adresu koristeći 
     funkciju `esp_efuse_mac_get_default()`.
   - Pretvori ovu MAC adresu u jedinstveni string format (npr. "ESP32_A1B2C3D4E5F6").
   - Ovaj string će služiti kao 'deviceName' u procesu provizioniranja.

2. Provjera Tokena u NVS (Non-Volatile Storage) memoriji
   - Prilikom pokretanja, a prije uspostave bilo kakve MQTT veze, kôd mora 
     inicijalizirati NVS (`nvs_flash_init`) i provjeriti postoji li već ključ pod nazivom "tb_token".

3. Scenarij A: Prvo pokretanje (Token nije pronađen u NVS-u)
   - Uređaj mora pokrenuti privremenu MQTT vezu.
   - Konfiguracija MQTT brokera:
     * URI: Konfiguriran putem Kconfig-a (ThingsBoard URL/IP adresa).
     * Korisničko ime (Username): Mora biti točno "provision" (fiksni string koji ThingsBoard zahtijeva za provizioniranje).
     * Lozinka (Password): Mora biti NULL ili prazna.
   - Nakon uspješnog spajanja na MQTT:
     * Pretplati se (Subscribe) na topic za odgovor: "/v1/devices/me/provision/response"
     * Objavi (Publish) JSON paket na topic za zahtjev: "/v1/devices/me/provision/request"
   - JSON paket mora strogo pratiti ovaj ThingsBoard format:
     {
       "deviceName": "<GENERIRANI_STRING_MAC_ADRESE>",
       "provisionDeviceKey": "<CONFIG_TB_PROVISION_KEY>",
       "provisionDeviceSecret": "<CONFIG_TB_PROVISION_SECRET>"
     }
   - Obrada odgovora:
     * Kada podaci stignu na topic za odgovor, iskoristi standardnu ESP-IDF `cJSON` biblioteku za parsiranje.
     * Provjeri je li polje "status" jednako "SUCCESS".
     * Izvuci vrijednost iz polja "credentialsValue". Ovaj string je naš novi, automatski generirani Access Token.
     * Spremi taj token string u NVS pod ključ "tb_token" i potvrdi promjene (commit).
     * Prekini vezu i uništi instancu privremenog MQTT klijenta za provizioniranje.
   - Prijeđi na Scenarij B.

4. Scenarij B: Normalan rad (Token postoji u NVS-u)
   - Pročitaj vrijednost "tb_token" iz NVS memorije.
   - Inicijaliziraj glavnu, trajnu MQTT vezu.
   - Konfiguracija MQTT brokera:
     * URI: Konfiguriran putem Kconfig-a (ThingsBoard URL/IP adresa).
     * Korisničko ime (Username): Iskoristi token string koji je učitan iz NVS-a.
     * Lozinka (Password): Mora biti NULL ili prazna.
   - Nakon spajanja, uređaj može normalno slati telemetrijske podatke na standardni topic:
     "v1/devices/me/telemetry"

--------------------------------------------------------------------------------
UPUTE ZA CLAUDE CODE (U INTERAKCIJI S REPOZITORIJEM)
--------------------------------------------------------------------------------

1. Analiziraj trenutnu strukturu repozitorija i pronađi gdje se nalazi glavna 
   implementacija MQTT klijenta (najčešće u `main.c` ili internoj komponenti za komunikaciju).
2. Ažuriraj `Kconfig` ili `Kconfig.projbuild` datoteku kako bi uključila sljedeće konfiguracijske parametre:
   - `CONFIG_TB_PROVISION_KEY` (string) -> ThingsBoard Provisioning Device Key
   - `CONFIG_TB_PROVISION_SECRET` (string) -> ThingsBoard Provisioning Device Secret
3. Refaktoriraj ili nadogradi postojeći C kôd kako bi integrirao ovu dvostupanjsku MQTT logiku 
   (Klijent za provizioniranje -> Pohrana u NVS -> Klijent za telemetriju).
4. Osiguraj robusnost: implementiraj osnovno upravljanje greškama (npr. ako provizioniranje 
   ne uspije ili vrati status koji nije SUCCESS, uređaj treba pokušati ponovno nakon određenog vremena).
5. Provjeri jesu li uključeni svi potrebni headeri (`esp_efuse.h`, `nvs_flash.h`, `nvs.h`, `cJSON.h`, `esp_mqtt.h`).

Molim te pregledaj kôd u repozitoriju, utvrdi koje datoteke treba modificirati i generiraj čistu, modularnu ESP-IDF C implementaciju.
================================================================================
