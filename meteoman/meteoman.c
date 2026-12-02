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
#define TOOL_VERSION            "0.4.0"
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L


#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <curl/curl.h>
#include <cjson/cJSON.h>
#include "raylib.h"

#define RAYGUI_IMPLEMENTATION
#include "raygui.h"

// LOCALITÀ
#define NOME_CITTA "Dossobuono, IT"
#define LATITUDINE "45.3933"
#define LONGITUDINE "10.9105"

// some custom colors
const Color accentColor = CLITERAL(Color){10, 20, 30, 255}; 
const Color primaryColor = CLITERAL(Color){55, 65, 70, 255}; 
const Color secondaryColor = CLITERAL(Color){218, 227, 227, 255};
const Color borderColor = CLITERAL(Color){149, 165, 166, 255};
const Color bgColor = CLITERAL(Color){236, 241, 241, 255};

char tmpBuffer[64] = { 0 };

typedef struct {
    // Dati attuali (current)
    float temp;
    float temp_percepita;
    int umidita;
    int nuvolosita;
    float pressione;
    float precipitazioni;
    float vento;
    int direzione_vento;
    int codice_meteo;
    bool is_giorno;

    // Metadati temporali
    char orario_aggiornamento[32]; // Es: "2026-11-30T08:45" o solo "08:45"
    int intervallo_sec;          // Es: 900 (secondi = 15 min)

    // Dati giornalieri
    float temp_min;
    float temp_max;
    float uv_max;

    // Stato
    bool valido;
    const char *errore;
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

// Scarica e analizza il JSON da Open-Meteo
DatiMeteo AggiornaMeteo(void) {
    DatiMeteo meteo = {0};
    meteo.errore = "Errore sconosciuto";


    char url[512];
    int len = snprintf(url, sizeof(url),
        "https://api.open-meteo.com/v1/forecast"
        "?latitude=%s&longitude=%s"
        "&current=temperature_2m,apparent_temperature,relative_humidity_2m,is_day,"
        "precipitation,weather_code,cloud_cover,pressure_msl,wind_speed_10m,wind_direction_10m"
        "&daily=temperature_2m_max,temperature_2m_min,uv_index_max"
        "&forecast_days=1"
        "&timezone=Europe%%2FRome",
        LATITUDINE, LONGITUDINE);

    if (len < 0 || (size_t)len >= sizeof(url)) {
        meteo.errore = "URL troppo lungo";
        return meteo;
    }

    MemoryBuffer chunk = { .data = calloc(1, 1), .size = 0 };
    if (!chunk.data) {
        meteo.errore = "Errore memoria";
        return meteo;
    }

    chunk.data[0] = '\0';

    CURL *curl = curl_easy_init();
    if (!curl) {
        free(chunk.data);
        meteo.errore = "Errore init curl";
        return meteo;
    }
        curl_easy_setopt(curl, CURLOPT_URL, url);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)&chunk);
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "RaylibMeteoApp/1.0");
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 5L);

        CURLcode res = curl_easy_perform(curl);
        if (res != CURLE_OK) {
            meteo.errore = curl_easy_strerror(res);
        } else {
                cJSON *json = cJSON_Parse(chunk.data);
                if (json) {
                    // 1. Parsing sezione "current"
                    cJSON *current = cJSON_GetObjectItemCaseSensitive(json, "current");
                    if (current) {
                        cJSON *t    = cJSON_GetObjectItemCaseSensitive(current, "temperature_2m");
                        cJSON *app  = cJSON_GetObjectItemCaseSensitive(current, "apparent_temperature");
                        cJSON *h    = cJSON_GetObjectItemCaseSensitive(current, "relative_humidity_2m");
                        cJSON *day  = cJSON_GetObjectItemCaseSensitive(current, "is_day");
                        cJSON *prec = cJSON_GetObjectItemCaseSensitive(current, "precipitation");
                        cJSON *c    = cJSON_GetObjectItemCaseSensitive(current, "weather_code");
                        cJSON *cld  = cJSON_GetObjectItemCaseSensitive(current, "cloud_cover");
                        cJSON *pres = cJSON_GetObjectItemCaseSensitive(current, "pressure_msl");
                        cJSON *w    = cJSON_GetObjectItemCaseSensitive(current, "wind_speed_10m");
                        cJSON *wdir = cJSON_GetObjectItemCaseSensitive(current, "wind_direction_10m");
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

                        if (cJSON_IsString(time_item) && (time_item->valuestring != NULL)) {
                        // Copia l'intera stringa (es. "2026-11-30T08:45")
                        snprintf(meteo.orario_aggiornamento, sizeof(meteo.orario_aggiornamento), "%s", time_item->valuestring);
                                 
                        // se si vuole  estrarre solo l'ora "08:45" (i caratteri dopo la 'T'):
                        //char *solo_ora = strchr(time_item->valuestring, 'T');
                        //if (solo_ora) snprintf(meteo.orario_aggiornamento, sizeof(meteo.orario_aggiornamento), "%s", solo_ora + 1);
                    }

                        if (cJSON_IsNumber(int_item)) {
                            meteo.intervallo_sec = int_item->valueint; // 900 secondi = 15 minuti
                        }

                        meteo.valido = true;
                        meteo.errore = NULL;
                    }

                    // 2. Parsing sezione "daily" (i valori sono array JSON, prendiamo l'indice 0 = oggi)
                    cJSON *daily = cJSON_GetObjectItemCaseSensitive(json, "daily");
                    if (daily) {
                        cJSON *tmax = cJSON_GetObjectItemCaseSensitive(daily, "temperature_2m_max");
                        cJSON *tmin = cJSON_GetObjectItemCaseSensitive(daily, "temperature_2m_min");
                        cJSON *uv   = cJSON_GetObjectItemCaseSensitive(daily, "uv_index_max");

                        if (cJSON_IsArray(tmax) && cJSON_GetArraySize(tmax) > 0)
                            meteo.temp_max = (float)cJSON_GetArrayItem(tmax, 0)->valuedouble;
                        if (cJSON_IsArray(tmin) && cJSON_GetArraySize(tmin) > 0)
                            meteo.temp_min = (float)cJSON_GetArrayItem(tmin, 0)->valuedouble;
                        if (cJSON_IsArray(uv) && cJSON_GetArraySize(uv) > 0)
                            meteo.uv_max = (float)cJSON_GetArrayItem(uv, 0)->valuedouble;
                    }

                    cJSON_Delete(json);
            }
            if (!meteo.valido) meteo.errore = "Errore parsing JSON";
        }

    curl_easy_cleanup(curl);
    free(chunk.data);
    return meteo;
}


// Calcola il colore del testo (BIANCO o NERO) con il miglior contrasto
Color GetContrastTextColor(Image img)
{
    Color *pixels = LoadImageColors(img);
    if (pixels == NULL) return BLACK;

    int totalPixels = img.width * img.height;
    double totalLuminance = 0.0;
    int validPixels = 0;

    for (int i = 0; i < totalPixels; i++)
    {
        // Ignora i pixel completamente trasparenti (utile per PNG con trasparenza)
        if (pixels[i].a > 128)
        {
            // Calcolo della luminanza percettiva (valore da 0.0 a 255.0)
            double lum = 0.299 * pixels[i].r + 0.587 * pixels[i].g + 0.114 * pixels[i].b;
            totalLuminance += lum;
            validPixels++;
        }
    }

    // Fondamentale: libera l'array allocato da LoadImageColors
    UnloadImageColors(pixels);

    if (validPixels == 0) return BLACK;

    double avgLuminance = totalLuminance / validPixels;

    // Soglia standard a metà scala (128 su 255)
    return (avgLuminance > 128.0) ? bgColor : RAYWHITE;
}


const char* DirezioneVento(int gradi) {
    const char *dirs[] = {"Nord", "NordEst", "Est", "SudEst", "Sud", "SudOvest", "Ovest", "NordOvest"};
    return dirs[((gradi + 22) % 360) / 45];
}

int main(void) {
    const int screenWidth = 320;
    const int screenHeight = 400;
    const  Vector2 center = {(screenWidth/2), (screenHeight/2)};

    // Set configuration flags for window creation
    SetConfigFlags(FLAG_VSYNC_HINT | FLAG_WINDOW_HIDDEN | FLAG_WINDOW_UNDECORATED | FLAG_WINDOW_ALWAYS_RUN | FLAG_WINDOW_TRANSPARENT | FLAG_MSAA_4X_HINT ); // | FLAG_MSAA_4X_HINT | FLAG_WINDOW_TOPMOST); 
    InitWindow(screenWidth, screenHeight, "meteoman");
    SetExitKey(KEY_Q);       // Disable KEY_ESCAPE to close window, X-button still works
    SetTargetFPS(60);

        // carica fonts con tutti i caraatteri da 32 (spazio) a 255 (caratteri estesi europei)
            int startGlyph = 32;
            int endGlyph = 255;
            int glyphCount = endGlyph - startGlyph + 1;

            // Allocachiamo l'array per i codepoints
            int *codepoints = (int *)malloc(sizeof(int) * glyphCount);
            for (int i = 0; i < glyphCount; i++) {
                codepoints[i] = startGlyph + i;
            }

    // Set UI style
    // Custom GUI font loading
    Font priFont = LoadFontEx("fonts/TTChocolates-Thin.otf", 72, codepoints, glyphCount);
    Font secFont = LoadFontEx("fonts/TTChocolates-Bold.otf", 24, codepoints, glyphCount);
    Font terFont = LoadFontEx("fonts/TTChocolates-Regular.otf", 20, codepoints, glyphCount);
    UnloadCodepoints(codepoints); 

    // Create framebuffer
    RenderTexture2D target = LoadRenderTexture(screenWidth, screenHeight);
    SetTextureFilter(target.texture, TEXTURE_FILTER_BILINEAR);

    // aggiornamento meteo all'avvio
    DatiMeteo meteo = AggiornaMeteo();
    
    Image image;
     //background image based on weather code
    switch (meteo.codice_meteo){
        case 0:
            image = LoadImage("assets/wcode_00.png");
            break;
        case 1:
            image = LoadImage("assets/wcode_01.png");
            break;
        case 2:
            image = LoadImage("assets/wcode_02.png");
            break;
        case 3:
            image = LoadImage("assets/wcode_03.png");
            break;
        case 45:
            image = LoadImage("assets/wcode_45d.png");
            break;
        default:
            image = LoadImage("assets/open-meteo.png");
            break;
    }

    Texture2D weatherTex = LoadTextureFromImage(image);
    Color textColor = GetContrastTextColor(image);
    UnloadImage(image);

    char *tempStr = calloc(32, sizeof(char));
    char *detStr = calloc(64, sizeof(char));


    // ora di avvio app
    // time_t now = time (NULL);
    // struct tm *t = localtime(&now);
    // strftime(tmpBuffer, sizeof(tmpBuffer), "%d/%m/%Y %H:%M", t);
    
    // inizia conteggio 900 secondi
    double ultimo_check = GetTime();
    double intervallo = (meteo.intervallo_sec > 0) ? (double)meteo.intervallo_sec : 900.0;
    //double intervallo = 60;
    int countdown;

    //SetWindowPosition(8,40);  
    ClearWindowState(FLAG_WINDOW_HIDDEN);


while (!WindowShouldClose()) {

//------------------------------------------------------------------------------
//  Update
//------------------------------------------------------------------------------
    // conto alla rovescia per l'update
    countdown = intervallo - (GetTime() - ultimo_check);

    //if (GetTime() - ultimo_check >= intervallo) {
    if (countdown <= 0 ) {
        ultimo_check = GetTime();
        meteo = AggiornaMeteo();
        printf("Codice meteo: %d\n",meteo.codice_meteo);
    } 

    int m = (countdown % 3600) / 60;
    int s = countdown % 60;

//------------------------------------------------------------------------------
// Draw
//------------------------------------------------------------------------------
    BeginTextureMode(target);
        ClearBackground(bgColor);
    EndTextureMode();


    BeginDrawing();
        ClearBackground (bgColor);
        DrawTexture(weatherTex, 0, 0, WHITE);
        //DrawRectangleLinesEx((Rectangle){0,0,screenWidth,screenHeight},4,bgColor);

        DrawText(TextFormat("OMW: %s",meteo.orario_aggiornamento),200,screenHeight-16,10,accentColor);
        DrawText(TextFormat("next update in: %02dmin %02dsec", m,s),6,screenHeight-16,10,accentColor);

        // Località
        snprintf(tempStr, 32, "%s", NOME_CITTA);
        Vector2 cityPos = MeasureTextEx(secFont, tempStr,(float)secFont.baseSize,0);
        DrawTextEx(secFont,tempStr, (Vector2){screenWidth-cityPos.x-8 ,center.y-194}, (float)secFont.baseSize,0, textColor);


        if (meteo.valido) {
            // temperatura
            snprintf(tempStr, 32, "%.1f° c", meteo.temp);
            Vector2 tempPos = MeasureTextEx(priFont,tempStr,(float)priFont.baseSize,-2);
            DrawTextEx(priFont,tempStr, (Vector2){screenWidth-tempPos.x-8,center.y-178}, (float)priFont.baseSize,-2, textColor);

            // Descrizione condizioni
            snprintf(tempStr, 32, "%s", DescrizioneMeteo(meteo.codice_meteo));
            Vector2 condPos = MeasureTextEx(secFont,tempStr,(float)secFont.baseSize,0);
            DrawTextEx(secFont,tempStr, (Vector2){screenWidth-condPos.x-8,center.y-46}, (float)secFont.baseSize,0, textColor);

            // Umidita relativa
            snprintf(detStr, 64, "Umidità relativa: %d%%", meteo.umidita );
            Vector2 humPos = MeasureTextEx(terFont,detStr,(float)terFont.baseSize,0);
            DrawTextEx(terFont, detStr, (Vector2){screenWidth-humPos.x-8, center.y - 18}, (float)terFont.baseSize,0, primaryColor);
        
            // vento e direzione
            snprintf(detStr, 64, "Vento: %.1f km/h da %s", meteo.vento, DirezioneVento(meteo.direzione_vento));
            Vector2 windPos = MeasureTextEx(terFont,detStr,(float)terFont.baseSize,0);
            DrawTextEx(terFont, detStr, (Vector2){screenWidth-windPos.x-8, center.y +2}, (float)terFont.baseSize,0, primaryColor);

        } else {
            DrawText(meteo.errore, 25, 70, 20, RED);
        }

        EndDrawing();
    }

    UnloadRenderTexture(target);
    UnloadTexture(weatherTex);
    UnloadFont(terFont);
    UnloadFont(priFont);
    UnloadFont(secFont);
    free(tempStr);
    free(detStr);
    CloseWindow();
    return 0;
}
