/**
 * Furniture Native Mod
 * Mod nativo (.so) para BlockLauncher, ARM 32-bit (armeabi-v7a).
 * Inspirado en MrCrayfish's Furniture Mod PE (GPLv2+).
 *
 * Que hace:
 *   1. Engancha Tile::initTiles con Substrate.
 *   2. Cuando el juego termina de crear sus bloques, crea los muebles
 *      usando el constructor y los setters EXPORTADOS por libminecraftpe.so
 *      (no depende de offsets ni de la estructura interna de Tile).
 *   3. Engancha I18n::get para dar nombre a los bloques.
 *
 * Todos los simbolos usados fueron comprobados como exportados en la
 * libminecraftpe.so de la version 0.14/0.15 (ver docs/SYMBOLS.md).
 * Si un simbolo falta, el mod lo registra en logcat y sigue SIN cerrar el juego.
 */
#include <jni.h>
#include <dlfcn.h>
#include <android/log.h>
#include <stdlib.h>
#include <string.h>
#include <string>

#define TAG "FurnitureNative"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

/* ------------------------------------------------------------------ */
/* Tabla de muebles                                                    */
/* ------------------------------------------------------------------ */
enum MatKind   { MAT_WOOD, MAT_STONE, MAT_CLOTH };
enum SoundKind { SND_WOOD, SND_STONE, SND_CLOTH };

struct FurnitureDef {
    int         id;
    const char *key;       /* descriptionId -> "tile.<key>.name"        */
    const char *name;      /* nombre visible                            */
    const char *texture;   /* nombre de textura en terrain-atlas        */
    MatKind     mat;
    SoundKind   sound;
    float       hardness;
    float       box[6];    /* x0,y0,z0,x1,y1,z1 (un solo AABB)          */
};

#define FURN_PREFIX "furniture_"

static const FurnitureDef kFurniture[] = {
 /* id   key                        nombre                texture        mat         sound      dur.  caja */
 { 243, FURN_PREFIX "wooden_chair",  "Wooden Chair",        "planks",      MAT_WOOD,  SND_WOOD,  1.0f, {0.125f,0.0f,0.125f, 0.875f,0.60f,0.875f} },
 { 242, FURN_PREFIX "wooden_table",  "Wooden Table",        "planks",      MAT_WOOD,  SND_WOOD,  1.5f, {0.10f, 0.0f,0.10f,  0.90f, 0.90f,0.90f } },
 { 241, FURN_PREFIX "wooden_coffee", "Wooden Coffee Table", "planks",      MAT_WOOD,  SND_WOOD,  1.0f, {0.10f, 0.0f,0.10f,  0.90f, 0.45f,0.90f } },
 { 240, FURN_PREFIX "stone_chair",   "Stone Chair",         "cobblestone", MAT_STONE, SND_STONE, 2.0f, {0.125f,0.0f,0.125f, 0.875f,0.60f,0.875f} },
 { 239, FURN_PREFIX "stone_table",   "Stone Table",         "cobblestone", MAT_STONE, SND_STONE, 2.5f, {0.10f, 0.0f,0.10f,  0.90f, 0.90f,0.90f } },
 { 238, FURN_PREFIX "stone_coffee",  "Stone Coffee Table",  "cobblestone", MAT_STONE, SND_STONE, 2.0f, {0.10f, 0.0f,0.10f,  0.90f, 0.45f,0.90f } },
 { 237, FURN_PREFIX "cabinet",       "Cabinet",             "planks",      MAT_WOOD,  SND_WOOD,  2.0f, {0.0f,  0.0f,0.0f,   1.0f,  1.0f, 1.0f  } },
 { 236, FURN_PREFIX "couch_white",   "White Couch",         "cloth",       MAT_CLOTH, SND_CLOTH, 0.8f, {0.0f,  0.0f,0.0f,   1.0f,  0.55f,1.0f  } },
 { 235, FURN_PREFIX "couch_green",   "Green Couch",         "cloth",       MAT_CLOTH, SND_CLOTH, 0.8f, {0.0f,  0.0f,0.0f,   1.0f,  0.55f,1.0f  } },
 { 234, FURN_PREFIX "couch_brown",   "Brown Couch",         "cloth",       MAT_CLOTH, SND_CLOTH, 0.8f, {0.0f,  0.0f,0.0f,   1.0f,  0.55f,1.0f  } },
 { 233, FURN_PREFIX "couch_red",     "Red Couch",           "cloth",       MAT_CLOTH, SND_CLOTH, 0.8f, {0.0f,  0.0f,0.0f,   1.0f,  0.55f,1.0f  } },
 { 232, FURN_PREFIX "couch_black",   "Black Couch",         "cloth",       MAT_CLOTH, SND_CLOTH, 0.8f, {0.0f,  0.0f,0.0f,   1.0f,  0.55f,1.0f  } },
};
static const int kFurnitureCount = (int)(sizeof(kFurniture) / sizeof(kFurniture[0]));

/* ------------------------------------------------------------------ */
/* Simbolos exportados por libminecraftpe.so                           */
/* ------------------------------------------------------------------ */
#define SYM_INIT_TILES   "_ZN4Tile9initTilesESt10shared_ptrI12TextureAtlasE"
#define SYM_TILE_CTOR    "_ZN4TileC2EiSsPK8Material"          /* Tile(int, std::string, const Material*) */
#define SYM_TILES        "_ZN4Tile5tilesE"                    /* Tile* Tile::tiles[256]  */
#define SYM_SOLID        "_ZN4Tile5solidE"                    /* bool  Tile::solid[256]  */
#define SYM_TRANSLUCENT  "_ZN4Tile11translucentE"             /* bool  Tile::translucent[256] */
#define SYM_SET_DESCID   "_ZN4Tile16setDescriptionIdERKSs"
#define SYM_SET_DESTROY  "_ZN4Tile14setDestroyTimeEf"
#define SYM_SET_EXPLODE  "_ZN4Tile14setExplodeableEf"
#define SYM_SET_SOUND    "_ZN4Tile12setSoundTypeERKNS_9SoundTypeE"
#define SYM_SET_LIGHTBLK "_ZN4Tile13setLightBlockEi"
#define SYM_SET_SHAPE    "_ZN4Tile8setShapeEffffff"
#define SYM_TILEITEM     "_ZN8TileItemC2Ei"
#define SYM_ITEMS        "_ZN4Item5itemsE"                    /* Item* Item::items[512]  */
#define SYM_I18N_GET     "_ZN4I18n3getERKSs"
#define SYM_MAT_WOOD     "_ZN8Material4woodE"
#define SYM_MAT_STONE    "_ZN8Material5stoneE"
#define SYM_MAT_CLOTH    "_ZN8Material5clothE"
#define SYM_SND_WOOD     "_ZN4Tile10SOUND_WOODE"
#define SYM_SND_STONE    "_ZN4Tile11SOUND_STONEE"
#define SYM_SND_CLOTH    "_ZN4Tile11SOUND_CLOTHE"

/* Memoria que reservamos para los objetos. Es MAYOR que sizeof(Tile) y
 * sizeof(TileItem) reales a proposito (sobrar bytes es seguro; faltar no).
 * Los objetos nunca se destruyen mientras el juego vive. */
#define TILE_ALLOC   0x400
#define ITEM_ALLOC   0x400

typedef void (*InitTiles_t)(void *atlasSharedPtr);                       /* shared_ptr por valor = puntero a temporal (ABI ARM) */
typedef void (*TileCtor_t)(void *self, int id, std::string tex, const void *material);
typedef void (*SetDescId_t)(void *self, const std::string &id);
typedef void (*SetFloat_t)(void *self, float v);
typedef void (*SetSound_t)(void *self, const void *soundType);
typedef void (*SetInt_t)(void *self, int v);
typedef void (*SetShape_t)(void *self, float, float, float, float, float, float);
typedef void (*TileItemCtor_t)(void *self, int id);
typedef std::string (*I18nGet_t)(const std::string &key);
typedef void (*MSHookFunction_t)(void *symbol, void *replace, void **result);

static void        *g_mc          = NULL;
static InitTiles_t  g_origInit    = NULL;
static I18nGet_t    g_origI18n    = NULL;
static bool         g_registered  = false;

static void *sym(const char *name) {
    void *p = g_mc ? dlsym(g_mc, name) : NULL;
    if (!p) LOGE("simbolo NO encontrado: %s", name);
    return p;
}

/* ------------------------------------------------------------------ */
/* Registro                                                            */
/* ------------------------------------------------------------------ */
static bool registerOne(const FurnitureDef &d) {
    void **tiles = (void **)sym(SYM_TILES);
    void **items = (void **)sym(SYM_ITEMS);
    TileCtor_t     ctor    = (TileCtor_t)    sym(SYM_TILE_CTOR);
    TileItemCtor_t itemCtor= (TileItemCtor_t)sym(SYM_TILEITEM);
    SetDescId_t    setDesc = (SetDescId_t)   sym(SYM_SET_DESCID);
    SetFloat_t     setDest = (SetFloat_t)    sym(SYM_SET_DESTROY);
    SetFloat_t     setExpl = (SetFloat_t)    sym(SYM_SET_EXPLODE);
    SetSound_t     setSnd  = (SetSound_t)    sym(SYM_SET_SOUND);
    SetInt_t       setLB   = (SetInt_t)      sym(SYM_SET_LIGHTBLK);
    SetShape_t     setShape= (SetShape_t)    sym(SYM_SET_SHAPE);
    bool *solid       = (bool *)sym(SYM_SOLID);
    bool *translucent = (bool *)sym(SYM_TRANSLUCENT);

    const char *matSym = d.mat == MAT_STONE ? SYM_MAT_STONE : (d.mat == MAT_CLOTH ? SYM_MAT_CLOTH : SYM_MAT_WOOD);
    const char *sndSym = d.sound == SND_STONE ? SYM_SND_STONE : (d.sound == SND_CLOTH ? SYM_SND_CLOTH : SYM_SND_WOOD);
    void **matPtr = (void **)sym(matSym);   /* Material::wood es un Material* */
    void  *snd    = sym(sndSym);

    if (!tiles || !items || !ctor || !itemCtor || !setDesc || !setDest || !setExpl ||
        !setSnd || !setLB || !setShape || !solid || !translucent || !matPtr || !snd) {
        LOGE("Faltan simbolos; se omite '%s'", d.name);
        return false;
    }
    if (d.id < 0 || d.id > 255) return false;
    if (tiles[d.id]) { LOGE("ID %d ya esta ocupado; se omite '%s'", d.id, d.name); return false; }

    /* --- Bloque --- */
    void *tile = calloc(1, TILE_ALLOC);
    if (!tile) return false;
    ctor(tile, d.id, std::string(d.texture), *matPtr);   /* el ctor se registra en Tile::tiles[id] */
    if (!tiles[d.id]) tiles[d.id] = tile;                /* por si acaso */

    setDesc(tile, std::string(d.key));
    setDest(tile, d.hardness);
    setExpl(tile, d.hardness * 3.0f);
    setSnd(tile, snd);
    setShape(tile, d.box[0], d.box[1], d.box[2], d.box[3], d.box[4], d.box[5]);

    bool full = d.box[0] <= 0.0f && d.box[1] <= 0.0f && d.box[2] <= 0.0f &&
                d.box[3] >= 1.0f && d.box[4] >= 1.0f && d.box[5] >= 1.0f;
    if (!full) {                       /* igual que las losas (slabs) */
        solid[d.id] = false;
        translucent[d.id] = true;
        setLB(tile, 0);
    }

    /* --- Item para poder tenerlo en el inventario --- */
    void *item = calloc(1, ITEM_ALLOC);
    if (!item) return false;
    itemCtor(item, d.id - 256);        /* TileItem(int): el item queda en Item::items[id] */
    if (!items[d.id]) items[d.id] = item;

    LOGI("Registrado: %s (id %d)", d.name, d.id);
    return true;
}

static void registerAll() {
    if (g_registered) return;
    g_registered = true;
    int ok = 0;
    for (int i = 0; i < kFurnitureCount; i++) if (registerOne(kFurniture[i])) ok++;
    LOGI("Muebles registrados: %d/%d", ok, kFurnitureCount);
}

/* ------------------------------------------------------------------ */
/* Hooks                                                               */
/* ------------------------------------------------------------------ */
static void hookInitTiles(void *atlasSharedPtr) {
    g_origInit(atlasSharedPtr);   /* primero los bloques del juego */
    registerAll();                /* luego los nuestros            */
}

static std::string hookI18nGet(const std::string &key) {
    /* key tiene la forma "tile.furniture_xxx.name" */
    if (key.compare(0, 5 + sizeof(FURN_PREFIX) - 1, "tile." FURN_PREFIX) == 0) {
        for (int i = 0; i < kFurnitureCount; i++) {
            std::string want = std::string("tile.") + kFurniture[i].key + ".name";
            if (key == want) return std::string(kFurniture[i].name);
        }
    }
    return g_origI18n(key);
}

static MSHookFunction_t findMSHook() {
    const char *libs[] = { "libmcpelauncher_tinysubstrate.so", "libsubstrate.so", NULL };
    for (int i = 0; libs[i]; i++) {
        void *h = dlopen(libs[i], RTLD_NOW | RTLD_GLOBAL);
        if (!h) continue;
        void *f = dlsym(h, "MSHookFunction");
        if (f) { LOGI("Usando %s", libs[i]); return (MSHookFunction_t)f; }
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Entrada                                                             */
/* ------------------------------------------------------------------ */
extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *vm, void *reserved) {
    (void)vm; (void)reserved;

    g_mc = dlopen("libminecraftpe.so", RTLD_NOW);
    if (!g_mc) { LOGE("No se pudo abrir libminecraftpe.so"); return JNI_VERSION_1_2; }

    MSHookFunction_t hook = findMSHook();
    if (!hook) { LOGE("MSHookFunction no disponible (falta Substrate)"); return JNI_VERSION_1_2; }

    void *init = sym(SYM_INIT_TILES);
    if (!init) return JNI_VERSION_1_2;

    /* Si los bloques ya se inicializaron (mod cargado tarde), registrar ya. */
    void **tiles = (void **)sym(SYM_TILES);
    bool alreadyInit = tiles && tiles[1] != NULL;     /* tiles[1] = piedra */

    hook(init, (void *)&hookInitTiles, (void **)&g_origInit);
    LOGI("Hook instalado en Tile::initTiles");

    void *i18n = sym(SYM_I18N_GET);
    if (i18n) hook(i18n, (void *)&hookI18nGet, (void **)&g_origI18n);

    if (alreadyInit) { LOGI("Bloques ya inicializados: registrando ahora"); registerAll(); }
    return JNI_VERSION_1_2;
}
