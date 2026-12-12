/*******************************************************************************************
*
*   Meteo Manager
*   A simple desktop meteo app made in C99 using raylib v6.0
*
*   Copyright (c) 2026 Andrea Antolini (@dasnoopy)
*
********************************************************************************************/

#define TOOL_NAME               "Meteo Manager"
#define TOOL_SHORT_NAME         "meteoman"
#define TOOL_VERSION            "1.4.0"
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <curl/curl.h>
#include <cjson/cJSON.h>
#include "raylib.h"
#include "time.h"
#include <unistd.h>

#define RAYGUI_IMPLEMENTATION
#include "raygui.h"

// // LOCALITÀ
#define MODELLO "&models=italia_meteo_arpae_icon_2i"
// italia solo 3 giorni previsioni /no uv index (vedere sul sito API omw i gg di previsione per altri modelli)

#define NOME_CITTA "Dossobuono, IT"
#define LATITUDINE "45.3933"
#define LONGITUDINE "10.9105"
#define GIORNI_PREVISIONE 3

// #define NOME_CITTA "Verona Villafranca Airport"
// #define LATITUDINE "45.3957"
// #define LONGITUDINE "10.8885"
// #define GIORNI_PREVISIONE 3

// Cache in memoria per i codici WMO (vanno da 0 a 99)
static Texture2D iconCache[100] = { 0 };
static bool iconLoaded[100] = { false };

// some custom colors
const Color fgAccent = CLITERAL(Color){236, 241, 241, 255};
const Color bgAccent = CLITERAL(Color){12, 161, 166, 255}; 

const Color primaryColor = CLITERAL(Color){55, 65, 70, 255}; 
const Color secondaryColor = CLITERAL(Color){95, 100, 103, 255};
const Color borderColor = CLITERAL(Color){149, 165, 166, 255};
const Color bgColor = CLITERAL(Color){218, 227, 227, 255};
//const Color bgColor = CLITERAL(Color){236, 241, 241, 255};

bool isCurrent = true; // true : all'avvio mostra condizioni attuali, false: mostra previsioni 5gg
//bool isDebug = false;
char tmpBuffer[64] = { 0 };
bool btnQuit = false;
bool btnDays = false;


typedef struct {
    char data[32];         // Es. "2026-11-30"
    int codice_meteo;      // Codice WMO (sole, pioggia, nuvole...)
    float temp_min;        // Minima del giorno (°C)
    float temp_max;        // Massima del giorno (°C)
    float prob_pioggia;    // Probabilità precipitazioni (%)
    float uv_max;          // Indice UV massimo
    char alba[32];         // Alba
    char tramonto[32];     // Tramonto
} PrevisioneGiorno;


typedef struct {
    float temp;
    float temp_percepita;
    int umidita;
    int nuvolosita;
    float pressione;
    float precipitazioni;
    float vento;
    int direzione_vento;
    int visibilita;
    int codice_meteo;
    bool is_giorno;

    // Metadati temporali
    char orario_aggiornamento[32]; // Es: "2026-11-30T08:45" o solo "08:45"
    int intervallo;          // 900 secondi / 15 min

    // Previsioni a 5 giorni (daily)
    PrevisioneGiorno giorni[GIORNI_PREVISIONE];
    int giorni_caricati;

    // Stato
    bool valido;
    char errore[128];
} DatiMeteo;

// Buffer per la risposta HTTP di libcurl
typedef struct {
    char *data;
    size_t size;
} MemoryBuffer;

// Callback di scrittura per libcurl (senza parentesi quadre)
static size_t WriteCallback(void *contents, size_t size, size_t nmemb, void *userp) {
    size_t realsize = size * nmemb;
    MemoryBuffer *mem = (MemoryBuffer *)userp;

    char *ptr = realloc(mem->data, mem->size + realsize + 1);
    if (!ptr) return 0;

    mem->data = ptr;
    memcpy(mem->data + mem->size, contents, realsize);
    mem->size += realsize;
    *(mem->data + mem->size) = '\0';

    return realsize;
}

// Restituisce una descrizione testuale in italiano del codice meteo WMO di Open-Meteo
const char* DescrizioneMeteo(int code) {
    switch (code) {
        // Cielo sereno e nuvolosità
        case 0:  return "Cielo sereno";
        case 1:  return "Prevalentemente sereno";
        case 2:  return "Parzialmente nuvoloso";
        case 3:  return "Nuvoloso";

        // Nebbia
        case 45: return "Nebbia";
        case 48: return "Nebbia con brina";

        // Pioviggine (Drizzle)
        case 51: return "Pioviggine leggera";
        case 53: return "Pioviggine moderata";
        case 55: return "Pioviggine intensa";
        case 56: return "Pioviggine gelata leggera";
        case 57: return "Pioviggine gelata intensa";

        // Pioggia (Rain)
        case 61: return "Pioggia leggera";
        case 63: return "Pioggia moderata";
        case 65: return "Pioggia forte";
        case 66: return "Pioggia gelata leggera";
        case 67: return "Pioggia gelata forte";

        // Neve (Snow)
        case 71: return "Nevicata leggera";
        case 73: return "Nevicata moderata";
        case 75: return "Nevicata abbondante";
        case 77: return "Nevischio / Granuli di neve";

        // Rovesci di pioggia (Rain showers)
        case 80: return "Rovesci leggeri";
        case 81: return "Rovesci moderati";
        case 82: return "Rovesci violenti";

        // Rovesci di neve (Snow showers)
        case 85: return "Rovesci di neve leggeri";
        case 86: return "Rovesci di neve forti";

        // Temporali (Thunderstorm)
        case 95: return "Temporale";
        case 96: return "Temporale con grandine leggera";
        case 99: return "Temporale con grandine forte";

        default: return "Condizioni sconosciute";
    }
}

DatiMeteo AggiornaMeteo(void) {
    DatiMeteo meteo = {0};
    meteo.valido = false;
    snprintf(meteo.errore, sizeof(meteo.errore), "Errore sconosciuto");

    char url[512];
    int len = snprintf(url, sizeof(url),
        "https://api.open-meteo.com/v1/forecast"
        "?latitude=%s&longitude=%s"
        "&current=temperature_2m,apparent_temperature,relative_humidity_2m,is_day,"
        "precipitation,weather_code,cloud_cover,pressure_msl,wind_speed_10m,wind_direction_10m,visibility"
        "%s" 
        "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max,uv_index_max,sunrise,sunset"
        "&forecast_days=%d"
        "&timezone=Europe%%2FRome",
        LATITUDINE, LONGITUDINE, MODELLO, GIORNI_PREVISIONE);


    if (len < 0 || (size_t)len >= sizeof(url)) {
        snprintf(meteo.errore, sizeof(meteo.errore), "URL troppo lungo");
        return meteo;
    }

    MemoryBuffer chunk = { .data = calloc(1, 1), .size = 0 };
    if (!chunk.data) {
        snprintf(meteo.errore, sizeof(meteo.errore), "Errore allocazione memoria");
        return meteo;
    }

    CURL *curl = curl_easy_init();
    if (!curl) {
        free(chunk.data);
        snprintf(meteo.errore, sizeof(meteo.errore), "Errore inizializzazione curl");
        return meteo;
    }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)&chunk);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "RaylibMeteoApp/1.0");
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 3L); // Timeout rapido se manca la rete

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        // Errore di rete (es. offline, DNS non risolto, timeout)
        snprintf(meteo.errore, sizeof(meteo.errore), "Rete: %s", curl_easy_strerror(res));
    } else {
        long http_code = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

        if (http_code != 200) {
            // Il server ha risposto con un codice di errore HTTP
            snprintf(meteo.errore, sizeof(meteo.errore), "Errore HTTP %ld", http_code);
        } else {
            cJSON *json = cJSON_Parse(chunk.data);
            if (json == NULL) {
                snprintf(meteo.errore, sizeof(meteo.errore), "JSON non valido");
            } else {
                // Controlla se Open-Meteo segnala un errore applicativo nel JSON
                cJSON *api_err = cJSON_GetObjectItemCaseSensitive(json, "error");
                if (cJSON_IsTrue(api_err)) {
                    cJSON *reason = cJSON_GetObjectItemCaseSensitive(json, "reason");
                    snprintf(meteo.errore, sizeof(meteo.errore), "API: %s", 
                             (cJSON_IsString(reason) && reason->valuestring) ? reason->valuestring : "Parametri errati");
                } else {
                    // 1. Parsing sezione "current"
                    cJSON *current = cJSON_GetObjectItemCaseSensitive(json, "current");
                    if (cJSON_IsObject(current)) {
                        cJSON *t         = cJSON_GetObjectItemCaseSensitive(current, "temperature_2m");
                        cJSON *app       = cJSON_GetObjectItemCaseSensitive(current, "apparent_temperature");
                        cJSON *h         = cJSON_GetObjectItemCaseSensitive(current, "relative_humidity_2m");
                        cJSON *day       = cJSON_GetObjectItemCaseSensitive(current, "is_day");
                        cJSON *prec      = cJSON_GetObjectItemCaseSensitive(current, "precipitation");
                        cJSON *c         = cJSON_GetObjectItemCaseSensitive(current, "weather_code");
                        cJSON *cld       = cJSON_GetObjectItemCaseSensitive(current, "cloud_cover");
                        cJSON *pres      = cJSON_GetObjectItemCaseSensitive(current, "pressure_msl");
                        cJSON *w         = cJSON_GetObjectItemCaseSensitive(current, "wind_speed_10m");
                        cJSON *wdir      = cJSON_GetObjectItemCaseSensitive(current, "wind_direction_10m");
                        cJSON *v         = cJSON_GetObjectItemCaseSensitive(current, "visibility");
                        cJSON *time_item = cJSON_GetObjectItemCaseSensitive(current, "time");
                        cJSON *int_item  = cJSON_GetObjectItemCaseSensitive(current, "interval");

                        if (cJSON_IsNumber(t))    meteo.temp = (float)t->valuedouble;
                        if (cJSON_IsNumber(app))  meteo.temp_percepita = (float)app->valuedouble;
                        if (cJSON_IsNumber(h))    meteo.umidita = h->valueint;
                        if (cJSON_IsNumber(day))  meteo.is_giorno = (day->valueint == 1);
                        if (cJSON_IsNumber(prec)) meteo.precipitazioni = (float)prec->valuedouble;
                        if (cJSON_IsNumber(c))    meteo.codice_meteo = c->valueint;
                        if (cJSON_IsNumber(cld))  meteo.nuvolosita = cld->valueint;
                        if (cJSON_IsNumber(pres)) meteo.pressione = (float)pres->valuedouble;
                        if (cJSON_IsNumber(w))    meteo.vento = (float)w->valuedouble;
                        if (cJSON_IsNumber(wdir)) meteo.direzione_vento = wdir->valueint;
                        if (cJSON_IsNumber(v))    meteo.visibilita = v->valueint;

                        if (cJSON_IsString(time_item) && (time_item->valuestring != NULL)) {
                            char *solo_ora = strchr(time_item->valuestring, 'T');
                            if (solo_ora) {
                                snprintf(meteo.orario_aggiornamento, sizeof(meteo.orario_aggiornamento), "%s", solo_ora + 1);
                            }
                        }

                        if (cJSON_IsNumber(int_item)) {
                            meteo.intervallo = int_item->valueint;
                        }

                        meteo.valido = true;
                        meteo.errore[0] = '\0'; // Pulisce il messaggio di errore
                    } else {
                        snprintf(meteo.errore, sizeof(meteo.errore), "Dati 'current' mancanti");
                    }

                    // 2. Parsing sezione "daily"
                    cJSON *daily = cJSON_GetObjectItemCaseSensitive(json, "daily");
                    if (cJSON_IsObject(daily)) {
                        cJSON *times    = cJSON_GetObjectItemCaseSensitive(daily, "time");
                        cJSON *time_sr  = cJSON_GetObjectItemCaseSensitive(daily, "sunrise");
                        cJSON *time_ss  = cJSON_GetObjectItemCaseSensitive(daily, "sunset");
                        cJSON *codes    = cJSON_GetObjectItemCaseSensitive(daily, "weather_code");
                        cJSON *tmax     = cJSON_GetObjectItemCaseSensitive(daily, "temperature_2m_max");
                        cJSON *tmin     = cJSON_GetObjectItemCaseSensitive(daily, "temperature_2m_min");
                        cJSON *prob_prec = cJSON_GetObjectItemCaseSensitive(daily, "precipitation_probability_max");
                        cJSON *uv       = cJSON_GetObjectItemCaseSensitive(daily, "uv_index_max");

                        if (cJSON_IsArray(times)) {
                            int count = cJSON_GetArraySize(times);
                            if (count > GIORNI_PREVISIONE) count = GIORNI_PREVISIONE;
                            meteo.giorni_caricati = count;
                            
                            for (int i = 0; i < meteo.giorni_caricati; i++) {
                                memset(&meteo.giorni[i], 0, sizeof(meteo.giorni[i]));
                                
                                cJSON *sr_item = cJSON_GetArrayItem(time_sr, i);
                                cJSON *ss_item = cJSON_GetArrayItem(time_ss, i);
                                cJSON *d_item  = cJSON_GetArrayItem(times, i);
                                cJSON *c_item  = cJSON_GetArrayItem(codes, i);
                                cJSON *max_it  = cJSON_GetArrayItem(tmax, i);
                                cJSON *min_it  = cJSON_GetArrayItem(tmin, i);
                                cJSON *p_item  = cJSON_GetArrayItem(prob_prec, i);
                                cJSON *u_item  = cJSON_GetArrayItem(uv, i);

                                if (cJSON_IsString(d_item) && d_item->valuestring) {
                                    snprintf(meteo.giorni[i].data, sizeof(meteo.giorni[i].data), "%s", d_item->valuestring);
                                }
                                
                                if (cJSON_IsString(sr_item) && sr_item->valuestring) {
                                    char *solo_ora = strchr(sr_item->valuestring, 'T');
                                    if (solo_ora) snprintf(meteo.giorni[i].alba, sizeof(meteo.giorni[i].alba), "%s", solo_ora + 1);
                                }

                                if (cJSON_IsString(ss_item) && ss_item->valuestring) {
                                    char *solo_ora = strchr(ss_item->valuestring, 'T');
                                    if (solo_ora) snprintf(meteo.giorni[i].tramonto, sizeof(meteo.giorni[i].tramonto), "%s", solo_ora + 1);
                                }

                                if (cJSON_IsNumber(c_item))  meteo.giorni[i].codice_meteo = c_item->valueint;
                                if (cJSON_IsNumber(max_it))  meteo.giorni[i].temp_max     = (float)max_it->valuedouble;
                                if (cJSON_IsNumber(min_it))  meteo.giorni[i].temp_min     = (float)min_it->valuedouble;
                                if (cJSON_IsNumber(p_item))  meteo.giorni[i].prob_pioggia = (float)p_item->valuedouble;
                                if (cJSON_IsNumber(u_item))  meteo.giorni[i].uv_max       = (float)u_item->valuedouble;
                            }
                        }
                    }
                }
                cJSON_Delete(json);
            }
        }
    }
curl_easy_cleanup(curl);
free(chunk.data);
return meteo;
}
    

Texture2D WeatherTexture(int weatherCode, bool isDay) {
    if (weatherCode < 0 || weatherCode >= 100) weatherCode = 0;

    // Se la texture è già in VRAM, la restituisce subito
    // if (iconLoaded[weatherCode]) {
    //     return iconCache[weatherCode];
    // }

    // Costruisce il percorso nella cartella cache (es. ~/.cache/meteo/0_day.png)
    char path[512];
    char dayNight = isDay ? 'd' : 'n';
    snprintf(path, sizeof(path), "assets/%02d%c.png", weatherCode, dayNight);

    // Verifica se il file esiste su disco (funzione nativa di raylib)
    if (FileExists(path)) {
        iconCache[weatherCode] = LoadTexture(path);
        // Filtro bilineare per scalare l'icona senza sgranarla
        SetTextureFilter(iconCache[weatherCode], TEXTURE_FILTER_BILINEAR);
        iconLoaded[weatherCode] = true;
    } else {
        // Fallback: crea una texture vuota o carica un'icona di default
        Image fallback = GenImageColor(64, 64, BLANK);
        iconCache[weatherCode] = LoadTextureFromImage(fallback);
        UnloadImage(fallback);
        iconLoaded[weatherCode] = true;
    }

    return iconCache[weatherCode];
}

void UnloadWeatherCache(void) {
    for (int i = 0; i < 100; i++) {
        if (iconLoaded[i]) {
            UnloadTexture(iconCache[i]);
            iconLoaded[i] = false;
        }
    }
}

const char* DirezioneVento(int gradi) {
    const char *dirs[] = {"Nord", "Nord-Est", "Est", "Sud-Est", "Sud", "Sud-Ovest", "Ovest", "Nord-Ovest"};
    return dirs[((gradi + 22) % 360) / 45];
}

bool FormatDateShortIT(const char *isoDate, char *outBuffer, size_t bufferSize) {
    int year, month, day;

    // 1. Estrae anno, mese e giorno dalla stringa "YYYY-MM-DD"
    if (sscanf(isoDate, "%d-%d-%d", &year, &month, &day) != 3) {
        return false;
    }

    // 2. Popola la struct tm
    struct tm timeinfo = {0};
    timeinfo.tm_year = year - 1900; // Gli anni in struct tm partono dal 1900
    timeinfo.tm_mon  = month - 1;   // I mesi vanno da 0 (Gennaio) a 11 (Dicembre)
    timeinfo.tm_mday = day;
    timeinfo.tm_isdst = -1;         // Lascia gestire l'ora legale al sistema

    // 3. mktime normalizza la data e calcola automaticamente tm_wday (0 = Domenica ... 6 = Sabato)
    if (mktime(&timeinfo) == (time_t)-1) {
        return false;
    }

    // 4. Nomi abbreviati in italiano (0 = Dom)
    static const char *DAYS_IT[] = {
        "Dom", "Lun", "Mar", "Mer", "Gio", "Ven", "Sab"
    };

    // 5. Formatta in "DDD, DD"
    int written = snprintf(outBuffer, bufferSize, "%s %02d",
                           DAYS_IT[timeinfo.tm_wday], timeinfo.tm_mday);

    return (written > 0 && (size_t)written < bufferSize);
}

int GetWeatherIconCodepoint(int weather_code, int is_day) {
    switch (weather_code) {
        case 0: // Sereno
            return is_day ? 0xf00d : 0xf02e; // wi-day-sunny : wi-night-clear
        case 1: // Prevalentemente sereno
        case 2: // Parzialmente nuvoloso
            return is_day ? 0xf002 : 0xf086; // wi-day-cloudy : wi-night-alt-cloudy
        case 3: // Coperto
            return 0xf013; // wi-cloudy
        case 45: // Nebbia
        case 48: // Nebbia con brina
            return is_day ? 0xf003 : 0xf04a; // wi-day-fog : wi-night-fog
        case 51: case 53: case 55: // Pioviggine
        case 56: case 57: // Pioviggine gelata
            return is_day ? 0xf009 : 0xf029; // wi-day-sprinkle : wi-night-alt-sprinkle
        case 61: case 63: case 65: // Pioggia
        case 66: case 67: // Pioggia gelata
            return is_day ? 0xf008 : 0xf028; // wi-day-rain : wi-night-alt-rain
        case 71: case 73: case 75: // Neve
        case 77: // Granelli di neve
            return is_day ? 0xf00a : 0xf02a; // wi-day-snow : wi-night-alt-snow
        case 80: case 81: case 82: // Rovesci di pioggia
            return is_day ? 0xf009 : 0xf029; // wi-day-showers : wi-night-alt-showers
        case 85: case 86: // Rovesci di neve
            return is_day ? 0xf00a : 0xf02a; // wi-day-snow : wi-night-alt-snow
        case 95: // Temporale
        case 96: case 99: // Temporale con grandine
            return is_day ? 0xf010 : 0xf02d; // wi-day-thunderstorm : wi-night-alt-thunderstorm
        default:
            return 0xf07b; // wi-na (icona non disponibile)
    }
}


int main(void) {
    const int screenWidth = 320;
    const int screenHeight = 360;
    const  Vector2 center = {(screenWidth/2), (screenHeight/2)};

    // Set configuration flags for window creation
    SetConfigFlags(FLAG_VSYNC_HINT | FLAG_WINDOW_HIDDEN | FLAG_WINDOW_UNDECORATED | FLAG_WINDOW_ALWAYS_RUN); // | FLAG_MSAA_4X_HINT | FLAG_WINDOW_TOPMOST); 
    InitWindow(screenWidth, screenHeight, "meteoman");
    SetExitKey(KEY_NULL);       // Disable KEY_ESCAPE to close window, X-button still works
    SetTargetFPS(60);

    // carica fonts con tutti i caraatteri da 32 (spazio) a 255 (caratteri estesi europei)
    int startGlyph = 32;
    int endGlyph = 255;
    int glyphCount = endGlyph - startGlyph + 1;

    // Allocazione array per i codepoints
    int *codepoints = (int *)malloc(sizeof(int) * glyphCount);
    for (int i = 0; i < glyphCount; i++) codepoints[i] = startGlyph + i;

    // Set UI style
    // Custom GUI font loading
    Font priFont = LoadFontEx("fonts/ManropeV5-ExtraBold.otf", 80, codepoints, glyphCount);
    Font pri2Font = LoadFontEx("fonts/ManropeV5-Bold.otf", 36, codepoints, glyphCount);
    Font secFont = LoadFontEx("fonts/ManropeV5-Medium.otf", 28, codepoints, glyphCount);
    Font terFont = LoadFontEx("fonts/SF-Mono-Regular.ttf", 16, codepoints, glyphCount);
    Font terBFont = LoadFontEx("fonts/SF-Mono-Bold.ttf",16, codepoints,glyphCount);
    UnloadCodepoints(codepoints); 

    SetTextureFilter(priFont.texture, TEXTURE_FILTER_BILINEAR);
    SetTextureFilter(pri2Font.texture, TEXTURE_FILTER_BILINEAR);
    SetTextureFilter(secFont.texture, TEXTURE_FILTER_BILINEAR);
    SetTextureFilter(terFont.texture, TEXTURE_FILTER_BILINEAR);

    // Elenco dei codepoint da estrarre dal file .ttf
    int iconCodepoints[] = {
        0xf00d, 0xf02e, 0xf002, 0xf086, 0xf013,
        0xf003, 0xf04a, 0xf009, 0xf029, 0xf008,
        0xf028, 0xf00a, 0xf02a, 0xf010, 0xf02d, 0xf07b
    };
    int count = sizeof(iconCodepoints) / sizeof(iconCodepoints[0]);

    // 2. Carica il font alla dimensione desiderata (es. 24px) e solo quelli sopra indicati, se ne servono altri aggiungerli
    Font weatherFont = LoadFontEx("fonts/weathericons-regular-webfont.ttf", 24, iconCodepoints, count);
    
    // Opzionale: filtro bilineare se vuoi ridimensionare l'icona in modo fluido
    SetTextureFilter(weatherFont.texture, TEXTURE_FILTER_BILINEAR);

    // Create framebuffer
    RenderTexture2D target = LoadRenderTexture(screenWidth, screenHeight);
    SetTextureFilter(target.texture, TEXTURE_FILTER_BILINEAR);

    // aggiornamento meteo all'avvio
    DatiMeteo meteo = AggiornaMeteo();
    if (meteo.valido) WeatherTexture(meteo.codice_meteo, meteo.is_giorno); 

    char *tempStr = calloc(64, sizeof(char));
    char *detStr = calloc(64, sizeof(char));


    // countdown fino al prossimo quarto d'ora...
    struct timespec ora_attuale; //, attesa;
    long secondi_rimanenti;
    // Leggi l'orologio di sistema al primo avvio..
    clock_gettime(CLOCK_REALTIME, &ora_attuale);
    // Calcola il timestamp esatto del prossimo quarto d'ora (multiplo di 900s)
    time_t prossimo_target = ((ora_attuale.tv_sec / meteo.intervallo) + 1) * meteo.intervallo;
    
    char formatted[16]; // "Ven, 04" richiede solo 8 byte, 16 è ampiamente sicuro

    // GuiStyle common settings
    GuiSetStyle(BUTTON, BORDER_WIDTH, 0);
    GuiSetStyle(DEFAULT, TEXT_SPACING, 2);
    GuiSetStyle(SCROLLBAR,ARROWS_VISIBLE,0); 
    GuiSetStyle(SCROLLBAR,SCROLL_SLIDER_PADDING,0);
    GuiSetStyle(DEFAULT, TEXT_ALIGNMENT_VERTICAL,1);


    // -------------------------------------------------------------------------
    // color GuiStyle widgets
    //--------------------------------------------------------------------------
    GuiSetStyle(DEFAULT, BACKGROUND_COLOR, ColorToInt(bgAccent));

    GuiSetStyle(DEFAULT, BORDER_COLOR_NORMAL, ColorToInt(borderColor));
    GuiSetStyle(DEFAULT, BASE_COLOR_NORMAL,   ColorToInt(bgAccent));
    GuiSetStyle(DEFAULT, TEXT_COLOR_NORMAL,   ColorToInt(fgAccent));

    GuiSetStyle(DEFAULT, BORDER_COLOR_FOCUSED, ColorToInt(borderColor));
    GuiSetStyle(DEFAULT, BASE_COLOR_FOCUSED,   ColorToInt(bgAccent));
    GuiSetStyle(DEFAULT, TEXT_COLOR_FOCUSED,   ColorToInt(secondaryColor));

    GuiSetStyle(DEFAULT, BORDER_COLOR_PRESSED, ColorToInt(borderColor));
    GuiSetStyle(DEFAULT, BASE_COLOR_PRESSED,   ColorToInt(bgAccent));
    GuiSetStyle(DEFAULT, TEXT_COLOR_PRESSED,   ColorToInt(primaryColor));

    GuiSetStyle(DEFAULT, BORDER_COLOR_DISABLED, ColorToInt(borderColor));
    GuiSetStyle(DEFAULT, BASE_COLOR_DISABLED,   ColorToInt(bgAccent));
    GuiSetStyle(DEFAULT, TEXT_COLOR_DISABLED,   ColorToInt(secondaryColor));

    GuiSetStyle(BUTTON, TEXT_COLOR_NORMAL,    ColorToInt(fgAccent));
    GuiSetStyle(BUTTON, TEXT_COLOR_FOCUSED,   ColorToInt(secondaryColor));
    GuiSetStyle(BUTTON, BASE_COLOR_NORMAL,   ColorToInt(bgAccent));  
    GuiSetStyle(BUTTON, BASE_COLOR_FOCUSED,   ColorToInt(bgAccent));  
    GuiSetStyle(BUTTON, BORDER_COLOR_FOCUSED, ColorToInt(borderColor));



    //SetWindowPosition(8,40);  
    ClearWindowState(FLAG_WINDOW_HIDDEN);


while (!WindowShouldClose()) {

//------------------------------------------------------------------------------
//  Update
//------------------------------------------------------------------------------
    
    // get frame time
    // float deltaTime = GetFrameTime();

    // conto alla rovescia per l'update
        secondi_rimanenti = prossimo_target - ora_attuale.tv_sec;

    if (secondi_rimanenti <= 0) {
        // Azione allo scadere del tempo (minuto 00, 15, 30, 45)
        // rileggi orario corrente
        clock_gettime(CLOCK_REALTIME, &ora_attuale);
        meteo = AggiornaMeteo();
        WeatherTexture(meteo.codice_meteo, meteo.is_giorno); 
        printf("Codice meteo: %d, %d \n",meteo.codice_meteo, meteo.is_giorno);
        // Calcola il timestamp esatto del prossimo quarto d'ora (multiplo di 900s)
        prossimo_target = ((ora_attuale.tv_sec / meteo.intervallo) + 1) * meteo.intervallo;
    } else {
        clock_gettime(CLOCK_REALTIME, &ora_attuale);
    }

    // Key events
    if (btnDays || IsKeyPressed(KEY_SPACE)) isCurrent = !isCurrent;
    if (btnQuit || IsKeyPressed(KEY_Q)) break;

    //if (IsKeyPressed(KEY_D)) isDebug = !isDebug;

    // Position label
    Vector2 textPos = { 0, 0 };

    // ora di avvio app
    time_t now = time (NULL);
    struct tm *t = localtime(&now);

//------------------------------------------------------------------------------
// Draw
//------------------------------------------------------------------------------
    BeginTextureMode(target);
        ClearBackground(bgColor);
    EndTextureMode();


    BeginDrawing();
        ClearBackground (bgColor);
        DrawRectangleRec((Rectangle){0,0,screenWidth,180},bgAccent);

        // close button
        btnQuit = GuiButton((Rectangle){screenWidth-28,8,20,20}, "#113#");

        // current / day prevision buttno
        btnDays = GuiButton((Rectangle){screenWidth-52,8,20,20}, "#189#");
        
        snprintf(detStr, 64, "Last update from OMW at: %s",meteo.orario_aggiornamento);
        int infoPos = MeasureText(detStr,10);
        DrawText(detStr,(screenWidth-infoPos)/2, screenHeight-13,10,primaryColor);
        //DrawText(TextFormat("Next update in: %02ldsec", secondi_rimanenti),8,screenHeight-12,10,secondaryColor);

        // Località
        snprintf(tempStr, 64, "%s", NOME_CITTA);
        textPos = MeasureTextEx(pri2Font, tempStr,(float)pri2Font.baseSize,-1);
        DrawTextEx(pri2Font,tempStr, (Vector2){8,center.y-182}, (float)pri2Font.baseSize,-1, fgAccent);

        DrawLine(6,36, screenWidth-6,36,bgColor);

        if (meteo.valido) {
            DrawTexture(iconCache[meteo.codice_meteo], 196, 56, WHITE);
            // Descrizione condizioni
            snprintf(tempStr, 64, "%s", DescrizioneMeteo(meteo.codice_meteo));
            textPos = MeasureTextEx(secFont,tempStr,(float)secFont.baseSize,-1);
            DrawTextEx(secFont,tempStr, (Vector2){8,center.y-142}, (float)secFont.baseSize,0, fgAccent);

            // temperatura
            snprintf(tempStr, 64, "%.1f°", meteo.temp);
            textPos = MeasureTextEx(priFont,tempStr,(float)priFont.baseSize,-2);
            DrawTextEx(priFont,tempStr, (Vector2){8,center.y-108}, (float)priFont.baseSize,-2, fgAccent);

            // temperatura percepita
            snprintf(tempStr, 64, "T. percepita: %.1f°c", meteo.temp_percepita);
            textPos = MeasureTextEx(terFont,tempStr,(float)terFont.baseSize,-1);
            DrawTextEx(terFont,tempStr, (Vector2){8,center.y-18}, (float)terFont.baseSize,-1, fgAccent);

            //if (isDebug) DrawText(TextFormat ("%d",meteo.codice_meteo),screenWidth-24,center.y-32,20,RED);

            if (isCurrent) {
                // data odierna
                strftime(tmpBuffer, sizeof(tmpBuffer), "%d %B, %H:%M", t);
                textPos = MeasureTextEx(terBFont,tmpBuffer,(float)terBFont.baseSize,0);
                DrawTextEx(terBFont, tmpBuffer, (Vector2){(screenWidth-textPos.x)/2 ,center.y + 8}, (float)terBFont.baseSize,0, primaryColor);

                // Nuvolosità
                snprintf(detStr, 64, "Nuvolosità         : %.1d%%", meteo.nuvolosita);
                textPos = MeasureTextEx(terFont,detStr,(float)terFont.baseSize,-1);
                DrawTextEx(terFont, detStr, (Vector2){24 , center.y + 34}, (float)terFont.baseSize,-1, secondaryColor);

                // Visibilità
                snprintf(detStr, 64, "Visibilità         : %.1f km", (float)meteo.visibilita / 1000);
                textPos = MeasureTextEx(terFont,detStr,(float)terFont.baseSize,-1);
                DrawTextEx(terFont, detStr, (Vector2){24 , center.y + 54}, (float)terFont.baseSize,-1, secondaryColor);

                // Umidita relativa
                snprintf(detStr, 64, "Umidità relativa   : %d%%", meteo.umidita );
                textPos = MeasureTextEx(terFont,detStr,(float)terFont.baseSize,-1);
                DrawTextEx(terFont, detStr, (Vector2){24 , center.y + 74}, (float)terFont.baseSize,-1, secondaryColor);
            
                // Precipitazioni (mm)
                snprintf(detStr, 64, "Precipitazioni     : %.2f mm", meteo.precipitazioni);
                textPos = MeasureTextEx(terFont,detStr,(float)terFont.baseSize,-1);
                DrawTextEx(terFont, detStr, (Vector2){24 , center.y + 94}, (float)terFont.baseSize,-1, secondaryColor);

                // vento e direzione
                snprintf(detStr, 64, "Vento              : %.1f km/h, %s", meteo.vento, DirezioneVento(meteo.direzione_vento));
                textPos = MeasureTextEx(terFont,detStr,(float)terFont.baseSize,-1);
                DrawTextEx(terFont, detStr, (Vector2){24 , center.y + 114}, (float)terFont.baseSize,-1, secondaryColor);

                // Pressione atmosferica
                snprintf(detStr, 64, "Pressione relativa : %.1f hPa", meteo.pressione);
                textPos = MeasureTextEx(terFont,detStr,(float)terFont.baseSize,-1);
                DrawTextEx(terFont, detStr, (Vector2){24 , center.y + 134}, (float)terFont.baseSize,-1, secondaryColor);

            } else {

            DrawTextEx(terBFont,"Previsione",(Vector2){26, center.y + 46},(float)terBFont.baseSize,-1,primaryColor);
            DrawTextEx(terBFont,"Alba",(Vector2){68, center.y + 70},(float)terBFont.baseSize,-1,primaryColor);
            DrawTextEx(terBFont,"Tramonto",(Vector2){40, center.y + 90},(float)terBFont.baseSize,-1,primaryColor);
            DrawTextEx(terBFont,"Pioggia",(Vector2){46, center.y + 110},(float)terBFont.baseSize,-1,primaryColor);
            DrawTextEx(terBFont,"Tmin/Tmax",(Vector2){32, center.y + 130},(float)terBFont.baseSize,-1,primaryColor);

            for (int i = 0; i < meteo.giorni_caricati; ++i) {
                 
                if (FormatDateShortIT(meteo.giorni[i].data, formatted, sizeof(formatted))) {
                    snprintf(detStr, 64, "%s", formatted);
                    textPos = MeasureTextEx(terBFont,detStr,(float)terBFont.baseSize,0);
                   DrawTextEx(terBFont, detStr, (Vector2){116 + (i * 64) ,center.y + 14}, (float)terBFont.baseSize, -1, primaryColor);
                   DrawLine(104 + (i*64),center.y + 16, 104 + (i*64),center.y + 146,borderColor);
                    }

                // Previsione Meteo
                int codepoint = GetWeatherIconCodepoint(meteo.giorni[i].codice_meteo, meteo.is_giorno);
                DrawTextCodepoint(weatherFont, codepoint, (Vector2){122 + (i * 64) ,center.y + 42}, 24.0f, primaryColor);

                // Alba
                snprintf(detStr, 64, "%s", meteo.giorni[i].alba);
                textPos = MeasureTextEx(terFont,detStr,(float)terFont.baseSize,0);
                DrawTextEx(terFont, detStr, (Vector2){114 + (i * 64) ,center.y + 70}, (float)terFont.baseSize,0, secondaryColor);

                // Tramonto
                snprintf(detStr, 64, "%s", meteo.giorni[i].tramonto);
                textPos = MeasureTextEx(terFont,detStr,(float)terFont.baseSize,0);
                DrawTextEx(terFont, detStr, (Vector2){114 + (i * 64) ,center.y + 90}, (float)terFont.baseSize,0, secondaryColor);

                // mm pioggia
                snprintf(detStr, 64, "%.0f%%", meteo.giorni[i].prob_pioggia);
                textPos = MeasureTextEx(terFont,detStr,(float)terFont.baseSize,0);
                DrawTextEx(terFont, detStr, (Vector2){122 + (i * 64) ,center.y + 110}, (float)terFont.baseSize,0, secondaryColor);

                // temp. minima e massima previste
                snprintf(detStr, 64, "%.f°/%.f°", meteo.giorni[i].temp_min, meteo.giorni[i].temp_max);
                textPos = MeasureTextEx(terFont,detStr,(float)terFont.baseSize,0);
                DrawTextEx(terFont, detStr, (Vector2){110 + (i * 64) ,center.y + 130}, (float)terFont.baseSize,0, secondaryColor);
                }
            }
        } else DrawText(meteo.errore, 90, 240, 20, RED);

        EndDrawing();
        }
    
    UnloadWeatherCache();
    UnloadRenderTexture(target);
    
    UnloadFont(weatherFont);
    UnloadFont(pri2Font);
    UnloadFont(terFont);
    UnloadFont(terBFont);
    UnloadFont(priFont);
    UnloadFont(secFont);
    free(tempStr);
    free(detStr);
    CloseWindow();
    return 0;
}
