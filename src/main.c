#include "raylib.h"
#include <math.h>

#include <stdio.h>

// [ADDED] battery: handheld hardware headers
#include <stdbool.h>

#ifndef HANDHELD_BUILD
#define HANDHELD_BUILD 0
#endif

#if HANDHELD_BUILD
  #include <fcntl.h>
  #include <sys/ioctl.h>
  #include <linux/i2c-dev.h>
  #include <unistd.h>
  #include <gpiod.h>
#endif
// [END ADDED]

const int hero_size = 16;
const int scale_mult = 3;
const int state_count = 4;

const float input_buffer_value = 0.1;
const float coyote_time_value =0.08;

static Sound jump_sfx;

#define max_wall_count 50
#define BG_LAYERS 2
#define BG_SCALE 4
#define BG_VERT_PARALAX 0.25 

enum sprite_direction {left = -1, right = 1};
enum animation_type { onetime = 0, repeating = 1 };
enum level_time {present, past, both};

enum state {idle, going_up, going_down, running};

// MENU
typedef enum { SCENE_PLAYING, SCENE_PAUSED, SCENE_QUIT } Scene;
typedef enum { MENU_RESUME, MENU_QUIT, MENU_COUNT } MenuItem;

#define MENU_BTN_W      200
#define MENU_BTN_H      50
#define MENU_BTN_GAP    70
#define MENU_FIRST_Y    220
#define MENU_FONT_SIZE  20
#define MENU_SEL_OFFSET 12 

// BATTERY
#define BATT_SRC_SIZE 16
#define HUD_SCALE     3      // 16 -> 48 px on screen
#define HUD_MARGIN    8

// [ADDED] battery: hardware constants
#define I2C_BUS          "/dev/i2c-10"
#define MAX17260_ADDR    0x36
#define REG_REPSOC       0x06

#define GPIO_CHIP        "/dev/gpiochip0"
#define LINE_FLT         3
#define LINE_CHG         4

#define BATT_POLL_GAUGE  30.0f   // seconds between fuel gauge reads
#define BATT_POLL_GPIO    0.5f   // seconds between charger GPIO reads
// [END ADDED]

// [ADDED] gamepad: input wrappers (keyboard OR handheld PCB gamepad)
// evdev -> raylib mapping per raylib rcore_drm.c:
//   BTN_A -> RIGHT_FACE_DOWN, BTN_B -> RIGHT_FACE_RIGHT, BTN_X -> RIGHT_FACE_LEFT, BTN_Y -> RIGHT_FACE_UP
//   BTN_TL -> LEFT_TRIGGER_1, BTN_TR -> RIGHT_TRIGGER_1, BTN_START -> MIDDLE_RIGHT, BTN_SELECT -> MIDDLE_LEFT
#define PAD 0

static bool in_left_down(void)        { return IsKeyDown(KEY_LEFT)      || IsGamepadButtonDown(PAD, GAMEPAD_BUTTON_LEFT_FACE_LEFT); }
static bool in_right_down(void)       { return IsKeyDown(KEY_RIGHT)     || IsGamepadButtonDown(PAD, GAMEPAD_BUTTON_LEFT_FACE_RIGHT); }

static bool in_jump_pressed(void)     { return IsKeyPressed(KEY_A)      || IsGamepadButtonPressed(PAD, GAMEPAD_BUTTON_RIGHT_FACE_DOWN); }   /* BTN_A */
static bool in_jump_released(void)    { return IsKeyReleased(KEY_A)     || IsGamepadButtonReleased(PAD, GAMEPAD_BUTTON_RIGHT_FACE_DOWN); }  /* BTN_A */

static bool in_timeswap_pressed(void) { return IsKeyPressed(KEY_X) || IsGamepadButtonPressed(PAD, GAMEPAD_BUTTON_RIGHT_FACE_UP); }   /* BTN_X / NORTH */
static bool in_reset_pressed(void)    { return IsKeyPressed(KEY_Y) || IsGamepadButtonPressed(PAD, GAMEPAD_BUTTON_RIGHT_FACE_LEFT); } /* BTN_Y / WEST  */
static bool in_pause_pressed(void)    { return IsKeyPressed(KEY_ESCAPE) || IsGamepadButtonPressed(PAD, GAMEPAD_BUTTON_MIDDLE_RIGHT); }      /* BTN_START (MENU) */

static bool in_vol_up_pressed(void)   { return IsKeyPressed(KEY_K)      || IsGamepadButtonPressed(PAD, GAMEPAD_BUTTON_LEFT_TRIGGER_1); }    /* BTN_TL */
static bool in_vol_down_pressed(void) { return IsKeyPressed(KEY_L)      || IsGamepadButtonPressed(PAD, GAMEPAD_BUTTON_RIGHT_TRIGGER_1); }   /* BTN_TR */

static bool in_confirm_pressed(void){
    return IsKeyPressed(KEY_ENTER)
        || IsGamepadButtonPressed(PAD, GAMEPAD_BUTTON_RIGHT_FACE_DOWN)   /* BTN_A */
        || IsGamepadButtonPressed(PAD, GAMEPAD_BUTTON_MIDDLE_LEFT);      /* BTN_SELECT */
}

static bool in_menu_up(void)          { return IsKeyPressed(KEY_UP)     || IsGamepadButtonPressed(PAD, GAMEPAD_BUTTON_LEFT_FACE_UP); }
static bool in_menu_down(void)        { return IsKeyPressed(KEY_DOWN)   || IsGamepadButtonPressed(PAD, GAMEPAD_BUTTON_LEFT_FACE_DOWN); }
// [END ADDED]

typedef enum { BATT_NORMAL = 0, BATT_CHARGING = 1, BATT_FAULT = 2 } BatteryStatus;

typedef struct Battery {
    int percent;             
    BatteryStatus status;
} Battery;


typedef struct Sprite{
    Texture2D texture;                  // the sprites texture that is used if no animation is playing
    Rectangle dest_rect;                // where the sprite will be drawn
    Rectangle hitbox;                   // rectangle used for collision detection
    Vector2 velocity;                   // velocity in the X and Y axis
    enum sprite_direction dir;          // direction the sprite is facing 
} Sprite;

typedef struct Player {
    Sprite sprite;                      // player sprite that will be used if no animations play

    bool on_ground;                     // true if player on ground 
    enum state state;                   // state that determines what animation should play
    float input_buffer;                 // buffer used for jumps
    float coyote_time;                  // coyote time
    enum level_time time;               // determines if the player is in the past or present and adjusts map accordingly
} Player;

typedef struct Wall{
    Rectangle hitbox;                   // rectangle that is used as the walls hitbox
    enum level_time time;               // determines if this wall exists in the past, present or both
} Wall;

typedef struct BgLayer {
    Texture2D texture;
    float scroll_factor;   // 0 = fixed, 1 = moves with the world
} BgLayer;

typedef struct Level{
    BgLayer backgrounds[2][BG_LAYERS];  // different backgrounds for past and present + bg layers
    int wall_number;                    // total number of walls 
    Wall walls[max_wall_count];         // list of all walls for all states (past, present and both)
    Vector2 player_spawn;               // player spawn location
    Rectangle level_goal;               // getting here completes the level 
    Vector2 level_size;                 // level bounds for camera locking
} Level;


typedef struct Animation{
    Texture2D texture;                  // spritesheet
    int number_of_frames;               // how many frames the spritesheet has
    int frame_size;                     // size of each frame (assuming square frames)
    int first;                          // what frame to start on
    int last;                           // which is the final frame
    int current;                        // what frame are we currentlu on

    float speed;
    float duration_left;
    enum animation_type type;           // repeating or onetime 
} Animation;



void set_player_state(Player* player){
    if (!player->on_ground)
        player->state = (player->sprite.velocity.y < 0) ? going_up : going_down;
    else if (player->sprite.velocity.x != 0)
        player->state = running;
    else 
        player->state = idle;
}


void animation_update(Animation* self, float delta_time){
    self->duration_left -= delta_time;

    if( self->duration_left <= 0 ){
        self->duration_left = self->speed;
        self->current += 1;

        if (self->current > self->last){
            switch (self->type)
            {
            case onetime:
                self->current = self->last;
                break;
            
            case repeating:
                self->current = self->first;
                break;
                
            default:
                break;
            }
        } 
    }
}

Rectangle animation_frame(Animation* self){
    int x = (self->current % self->number_of_frames) * self->frame_size;
    int y = (self->current / self->number_of_frames) * self->frame_size;

    return (Rectangle) { .x=x, .y=y, .height=self->frame_size, .width=self->frame_size };
}

void animation_reset(Animation* self){
    self->current = 0;
    self->duration_left = self->speed;
}




void reset_player(Player* player, Level* level){
    //temporary reset
    if (in_reset_pressed()){
        player->sprite.dest_rect.x = level->player_spawn.x;
        player->sprite.dest_rect.y = level->player_spawn.y;
        player->sprite.velocity = (Vector2){ 0, 0 };
        player->on_ground = false;
        player->state = idle;
        player->input_buffer = 0;
        player->coyote_time = 0;
    }
}

void move_player(Player* player, float delta_time){
    player->sprite.velocity.x = 0;
    if(in_right_down()){
        player->sprite.velocity.x += 150;
        player->sprite.dir = right;
    }

    if(in_left_down()){
        player->sprite.velocity.x -= 150;
        player->sprite.dir = left;
    }

    //JUMP
    if (in_jump_pressed())
        player->input_buffer = input_buffer_value;
    else
        player->input_buffer -= delta_time;
    
    if (player->on_ground)
        player->coyote_time = coyote_time_value;
    else
        player->coyote_time -= delta_time;

    if (player->coyote_time > 0 && player->input_buffer > 0)
    {
        player->sprite.velocity.y = -500;
        player->input_buffer = 0;
        player->coyote_time = 0;
        PlaySound(jump_sfx); 
    }
    
    // enables variable jump height
    if (in_jump_released() && player->sprite.velocity.y < 0)
    {
        player->sprite.velocity.y *= 0.2;
    }
}

void apply_velocity_x(Sprite* sprite, float delta_time){
    sprite->dest_rect.x += sprite->velocity.x * delta_time;
    }

void apply_velocity_y(Sprite* sprite, float delta_time){
    sprite->dest_rect.y += sprite->velocity.y * delta_time;
}

void gravity(Player* player, float delta_time){
    player->sprite.velocity.y += 1200 * delta_time;
    if (player->sprite.velocity.y > 600){
        player->sprite.velocity.y = 600;
    }
}

void chceck_collisions_y(Player* player, Wall tiles[], int tile_ammount ){
    player->on_ground = false;
    for (size_t i = 0; i < tile_ammount; i++){
        if (CheckCollisionRecs(player->sprite.dest_rect, tiles[i].hitbox) && (player->time == tiles[i].time || tiles[i].time == both)){
            // reverse overlap
            if (player->sprite.dest_rect.y > tiles[i].hitbox.y){
                // player is below platform
                player->sprite.dest_rect.y = tiles[i].hitbox.y + tiles[i].hitbox.height; 
            } else{
                // player is above platform
                player->sprite.dest_rect.y = tiles[i].hitbox.y - player->sprite.dest_rect.height;
                player->on_ground = true;
            }
            player->sprite.velocity.y = 0; //either bumps head and falls or prevents gravity from maxing out
        }
    }
}

void chceck_collisions_x(Player* player, Wall tiles[], int tile_ammount ){
    for (size_t i = 0; i < tile_ammount; i++){
        if (CheckCollisionRecs(player->sprite.dest_rect, tiles[i].hitbox) && (player->time == tiles[i].time || tiles[i].time == both)){
            // reverse overlap
            if (player->sprite.dest_rect.x > tiles[i].hitbox.x){
                // player is coming from right
                player->sprite.dest_rect.x = tiles[i].hitbox.x + tiles[i].hitbox.width; 
            } else{
                // player is above platform
                player->sprite.dest_rect.x = tiles[i].hitbox.x - player->sprite.dest_rect.width;
            }
        }
    }
}



void change_time (Player* player){
    if (in_timeswap_pressed()){
        if (player->time == present){
            player->time = past;
        }
        else
            player->time = present;
    }
}


void update_camera(Camera2D* camera, Player* player, Level* level){
    camera->target = (Vector2) {player->sprite.dest_rect.x +player->sprite.dest_rect.width / 2, player->sprite.dest_rect.y +player->sprite.dest_rect.width / 2};

    if (camera->target.x < camera->offset.x)
		camera->target.x = camera->offset.x;

	if (camera->target.x > level->level_size.x - camera->offset.x)
		camera->target.x = level->level_size.x - camera->offset.x;

	if (camera->target.y < camera->offset.y)
		camera->target.y = camera->offset.y;

	if (camera->target.y > level->level_size.y - camera->offset.y)
	    camera->target.y = level->level_size.y - camera->offset.y;
}

void volume_up(){
    if (in_vol_up_pressed()){
            if (GetMasterVolume() == 1){
                return;
            } else
                SetMasterVolume(GetMasterVolume()+0.25);
        }
}

void volume_down(){
    if (in_vol_down_pressed()){
        if (GetMasterVolume() == 0){
            return;
        } else
            SetMasterVolume(GetMasterVolume()-0.25);
    }
}

//CLAUDE's contributions
void draw_bg_layer(BgLayer layer, Camera2D camera, Vector2 level_size){
    // world coords at the top-left corner of the screen
    float cam_x = camera.target.x - camera.offset.x / camera.zoom;
    float cam_y = camera.target.y - camera.offset.y / camera.zoom;

    float w = layer.texture.width  * BG_SCALE;
    float h = layer.texture.height * BG_SCALE;

    // bottom-anchored when the camera is at the lowest point, drifting down as it rises
    float cam_y_max = level_size.y - GetScreenHeight();        // 720 - 480 = 240
    float y = (GetScreenHeight() - h)
            + (cam_y_max - cam_y) * layer.scroll_factor * BG_VERT_PARALAX;

    float start = fmodf(-cam_x * layer.scroll_factor, w);
    if (start > 0) start -= w;

    for (float x = start; x < GetScreenWidth(); x += w)
        DrawTextureEx(layer.texture, (Vector2){ x, y }, 0, BG_SCALE, WHITE);
}

void menu_button(Rectangle r, const char* label, bool selected){
    Color fill   = selected ? (Color){230, 200,  80, 255} : (Color){ 90,  90, 100, 255};
    Color border = selected ? RAYWHITE                    : (Color){ 40,  40,  45, 255};
    Color text   = selected ? BLACK                       : RAYWHITE;

    if (selected) r.x -= MENU_SEL_OFFSET;

    DrawRectangleRec(r, fill);
    DrawRectangleLinesEx(r, selected ? 3 : 2, border);

    int tw = MeasureText(label, MENU_FONT_SIZE);
    DrawText(label,
             r.x + (r.width - tw) / 2,
             r.y + (r.height - MENU_FONT_SIZE) / 2,
             MENU_FONT_SIZE, text);

    if (selected)
        DrawText(">", r.x - 25, r.y + (r.height - MENU_FONT_SIZE) / 2, MENU_FONT_SIZE, RAYWHITE);
}

void draw_pause_menu(Scene* scene, int* selected){
    const char* labels[MENU_COUNT] = { "RESUME", "QUIT" };

    if (in_menu_down()) *selected = (*selected + 1) % MENU_COUNT;
    if (in_menu_up())   *selected = (*selected + MENU_COUNT - 1) % MENU_COUNT;

    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), (Color){0, 0, 0, 150});

    int tw = MeasureText("PAUSED", 40);
    DrawText("PAUSED", (GetScreenWidth() - tw) / 2, 120, 40, RAYWHITE);

    for (int i = 0; i < MENU_COUNT; i++){
        Rectangle r = {
            (GetScreenWidth() - MENU_BTN_W) / 2.0f,
            MENU_FIRST_Y + i * MENU_BTN_GAP,
            MENU_BTN_W, MENU_BTN_H
        };
        menu_button(r, labels[i], i == *selected);
    }

    if (in_confirm_pressed()){
        switch (*selected){
            case MENU_RESUME: *scene = SCENE_PLAYING; break;
            case MENU_QUIT:   *scene = SCENE_QUIT;    break;
        }
    }
}

// [ADDED] battery: hardware layer
#if HANDHELD_BUILD

static struct gpiod_line_request *chg_request = NULL;

bool gpio_init(void){
    struct gpiod_chip *chip = gpiod_chip_open(GPIO_CHIP);
    if (!chip) return false;

    struct gpiod_line_settings *settings = gpiod_line_settings_new();
    gpiod_line_settings_set_direction(settings, GPIOD_LINE_DIRECTION_INPUT);

    unsigned int offsets[2] = { LINE_FLT, LINE_CHG };
    struct gpiod_line_config *lcfg = gpiod_line_config_new();
    gpiod_line_config_add_line_settings(lcfg, offsets, 2, settings);

    struct gpiod_request_config *rcfg = gpiod_request_config_new();
    gpiod_request_config_set_consumer(rcfg, "timekeeper");

    chg_request = gpiod_chip_request_lines(chip, rcfg, lcfg);

    gpiod_request_config_free(rcfg);
    gpiod_line_config_free(lcfg);
    gpiod_line_settings_free(settings);
    gpiod_chip_close(chip);

    if (!chg_request) TraceLog(LOG_WARNING, "GPIO request failed");
    return chg_request != NULL;
}

void gpio_close(void){
    if (chg_request) gpiod_line_request_release(chg_request);
}

int read_charger_status(void){
    if (!chg_request) return -1;

    enum gpiod_line_value values[2];
    unsigned int offsets[2] = { LINE_FLT, LINE_CHG };
    if (gpiod_line_request_get_values_subset(chg_request, 2, offsets, values) < 0)
        return -1;

    if (values[0] == GPIOD_LINE_VALUE_INACTIVE) return BATT_FAULT;     // #FLT low = fault
    if (values[1] == GPIOD_LINE_VALUE_INACTIVE) return BATT_CHARGING;  // #CHG low = charging
    return BATT_NORMAL;
}

int battery_read_percent(void){
    int fd = open(I2C_BUS, O_RDWR);
    if (fd < 0) return -1;
    if (ioctl(fd, I2C_SLAVE, MAX17260_ADDR) < 0){ close(fd); return -1; }

    unsigned char reg = REG_REPSOC;
    unsigned char buf[2];
    int ok = (write(fd, &reg, 1) == 1) && (read(fd, buf, 2) == 2);
    close(fd);
    if (!ok) return -1;

    int raw = buf[0] | (buf[1] << 8);
    return (raw + 128) / 256;           // RepSOC LSB = 1/256 %
}

#else   // desktop stubs

bool gpio_init(void){ return true; }
void gpio_close(void){}
int  read_charger_status(void){ return BATT_NORMAL; }

int battery_read_percent(void){
    // cycles 100/75/50/25/0 for testing; divisor matches BATT_POLL_GAUGE
    // (with /3 every 30 s poll landed on the same value, so it always showed 100)
    return 100 - ((int)(GetTime() / BATT_POLL_GAUGE) % 5) * 25;
}

#endif
// [END ADDED]

// [CHANGED] battery_read: stub replaced with cached polling of the hardware layer
Battery battery_read(void){
    static Battery cached = { 100, BATT_NORMAL };
    static float next_gauge = 0.0f, next_gpio = 0.0f;
    float now = GetTime();

    if (now >= next_gauge){
        next_gauge = now + BATT_POLL_GAUGE;
        int p = battery_read_percent();
        if (p >= 0) cached.percent = p;
    }
    if (now >= next_gpio){
        next_gpio = now + BATT_POLL_GPIO;
        int s = read_charger_status();
        if (s >= 0) cached.status = (BatteryStatus)s;
    }
    return cached;
}
// [END CHANGED]

int battery_column(int percent){
    if (percent >= 95) return 4;
    if (percent >= 75)  return 3;
    if (percent >= 50)  return 2;
    if (percent >= 25)  return 1;
    return 0;
}

void draw_battery(Texture2D sheet, Battery b){
    Rectangle src = {
        battery_column(b.percent) * BATT_SRC_SIZE,
        b.status * BATT_SRC_SIZE,
        BATT_SRC_SIZE, BATT_SRC_SIZE
    };

    float size = BATT_SRC_SIZE * HUD_SCALE;
    Rectangle dest = {
        GetScreenWidth() - size - HUD_MARGIN,
        HUD_MARGIN,
        size, size
    };

    DrawTexturePro(sheet, src, dest, (Vector2){0, 0}, 0.0f, WHITE);
}


int main (void){

    // WINDOW MANAGEMENT 
    InitWindow(640, 480, "TimeKeeper's Trouble");
    //ToggleBorderlessWindowed();

    InitAudioDevice();
    SetMasterVolume(1);
        

    SetTargetFPS(60);
    SetExitKey(KEY_NULL);
    gpio_init();                                    // [ADDED] battery
    Scene scene = SCENE_PLAYING;
    int menu_selected = MENU_RESUME;

    // LOAD TEXTURES 
    Texture2D player_idle_texture = LoadTexture("asset_pack/hero_sprites/herochar_idle_anim_strip_4.png");
    Texture2D player_going_up_texture = LoadTexture("asset_pack/hero_sprites/herochar_jump_up_anim_strip_3.png");
    Texture2D player_going_down_texture = LoadTexture("asset_pack/hero_sprites/herochar_jump_down_anim_strip_3.png");
    Texture2D player_running_texture = LoadTexture("asset_pack/hero_sprites/herochar_run_anim_strip_6.png");

    // Texture2D background_present = LoadTexture("asset_pack/tiles_bgs/background.png");
    // Texture2D background_past = LoadTexture("asset_pack/tiles_bgs/background_edited.png");

    Texture2D bg_far_present = LoadTexture("asset_pack/tiles_bgs/bg_0.png");
    Texture2D bg_far_past = LoadTexture("asset_pack/tiles_bgs/bg_0_past.png");
    
    Texture2D bg_close_present = LoadTexture("asset_pack/tiles_bgs/bg_1.png");
    Texture2D bg_close_past = LoadTexture("asset_pack/tiles_bgs/bg_1_past.png"); 

    Texture2D battery_status = LoadTexture("asset_pack/hud_elements/battery_status.png");

    // LOAD SOUNDS
    jump_sfx = LoadSound("asset_pack/sound/jump-2.wav");
    Music bg_music = LoadMusicStream("asset_pack/sound/piano_loops.wav");
    bg_music.looping = true;
    PlayMusicStream(bg_music);

    //LEVELS
    Level current_level;
    Level level1 = (Level){
        // .backgrounds[present] = background,
        // .backgrounds[past] = background_edited,
        
        .wall_number = 10,
        .walls = {
                (Wall) {(Rectangle) {0, 0, 20, 720}, both},
                (Wall){(Rectangle){0, 680, 1280, 40}, both},
                (Wall){(Rectangle){1260, 0, 20, 720}, both},
                (Wall){(Rectangle){361, 654, 99, 26}, both},
                (Wall){(Rectangle){496, 571, 125, 20}, both},
                (Wall){(Rectangle){826, 548, 53, 20}, both},
                (Wall){(Rectangle){1130, 550, 150, 170}, both},

                (Wall){(Rectangle){925, 535, 90, 20}, present},

                (Wall){(Rectangle){677, 571, 90, 20}, past},
                (Wall){(Rectangle){1027, 535, 90,20}, past}
            },

        .player_spawn = (Vector2) {86,170},
        .level_goal = (Rectangle) {640, 1350, 48,48},

        .level_size = (Vector2) {640*2, 480*1.5}
    };
    Level level2 = (Level){
        // .backgrounds[present] = background,
        // .backgrounds[past] = background_edited,
        
        .wall_number = 26,
        .walls = {
                (Wall){(Rectangle){0,0,20,720}, both},
                (Wall){(Rectangle){0,680,2560,40}, both},
                (Wall){(Rectangle){2540,0,20,720}, both},
                (Wall){(Rectangle){205,654,99,26}, both},
                (Wall){(Rectangle){340,571,125,20}, both},
                (Wall){(Rectangle){707,548,53,20}, both},
                (Wall){(Rectangle){1065,518,173,162}, both},
                (Wall){(Rectangle){1295,518,53,20}, both},
                (Wall){(Rectangle){1418,518,53,20}, both},
                (Wall){(Rectangle){1541,518,53,20}, both},
                (Wall){(Rectangle){1664,518,53,20}, both},
                (Wall){(Rectangle){1757,518,117,162}, both},
                (Wall){(Rectangle){1916,508,53,20}, both},
                (Wall){(Rectangle){1977,454,53,20}, both},
                (Wall){(Rectangle){2055,402,53,20}, both},
                (Wall){(Rectangle){2145,364,53,20}, both},
                (Wall){(Rectangle){2234,345,146,20}, both},
                (Wall){(Rectangle){2145,272,95,20}, both},
                (Wall){(Rectangle){2340,272,200,20}, both},
                
                (Wall){(Rectangle){841,518,90,20}, present},
                (Wall){(Rectangle){1373,418,20,90}, present},
                (Wall){(Rectangle){1619,418,20,90}, present},

                (Wall){(Rectangle){546,571,90,20}, past},
                (Wall){(Rectangle){943,518,90,20}, past},
                (Wall){(Rectangle){1496,418,20,90}, past},
                (Wall){(Rectangle){2240,272,100,20}, past}
            },

        .player_spawn = (Vector2) {82,626},
        .level_goal = (Rectangle ){640, 1350, 48,48},

        .level_size = (Vector2) {2560, 720}
    };
    Level level3 = (Level){
        .backgrounds[present][0] = (BgLayer) {bg_far_present, 0.25},
        .backgrounds[present][1] = (BgLayer) {bg_close_present, 0.55},
        .backgrounds[past][0] = (BgLayer) {bg_far_past, 0.25},
        .backgrounds[past][1] = (BgLayer) {bg_close_past, 0.55},
        
        .wall_number = 26,
        .walls = {
            (Wall){(Rectangle) {0,0,20,720}, both},
            (Wall){(Rectangle) {0,680,2560,40}, both},
            (Wall){(Rectangle) {155,656,99,26}, both},
            (Wall){(Rectangle) {296,571,125,20}, both},
            (Wall){(Rectangle) {664,548,53,20}, both},
            (Wall){(Rectangle) {1052,518,173,162}, both},
            (Wall){(Rectangle) {1274,518,53,20}, both},
            (Wall){(Rectangle) {1418,518,53,20}, both},
            (Wall){(Rectangle) {1541,518,53,20}, both},
            (Wall){(Rectangle) {1664,518,53,20}, both},
            (Wall){(Rectangle) {1757,518,117,162}, both},
            (Wall){(Rectangle) {1935,508,53,20}, both},
            (Wall){(Rectangle) {1939,226,61,20}, both},
            (Wall){(Rectangle) {2114,226,446,20}, both},
            (Wall){(Rectangle) {2155,246,405,474}, both},
            (Wall){(Rectangle) {2540,0,20,720}, both},
            
            (Wall){(Rectangle) {502,571,90,20}, past},
            (Wall){(Rectangle) {895,518,90,20}, past},
            (Wall){(Rectangle) {1496,406,20,102}, past},
            (Wall){(Rectangle) {2027,473,53,20}, past},
            (Wall){(Rectangle) {2000,226,114,20}, past},
            
            (Wall){(Rectangle) {793,518,90,20}, present},
            (Wall){(Rectangle) {1373,406,20,102}, present},
            (Wall){(Rectangle) {1619,406,20,102}, present},
            (Wall){(Rectangle) {2027,396,53,20}, present},
            (Wall){(Rectangle) {2027,311,53,20}, present}
        },

        .player_spawn = (Vector2) {82,626},
        .level_goal = (Rectangle) {2343,178, 48, 48},

        .level_size = (Vector2) {2560, 720}
    };

    // temporary level select
    current_level = level3;

    // CAMERA
    Camera2D camera = { 0 };
    camera.offset = (Vector2){ GetRenderWidth()/2, GetRenderHeight()/2 };
    camera.rotation = 0;
    camera.zoom = 1;
    
    // CREATE PLAYER
    Player player = (Player){ 
        (Sprite){
            .texture = player_idle_texture,
            .dest_rect = (Rectangle) {.x = current_level.player_spawn.x, .y = current_level.player_spawn.y, .width = hero_size*scale_mult, .height = hero_size*scale_mult},
            .hitbox = (Rectangle) {},
            .dir = right
        },

        .on_ground = false,
        .state = idle,
        .input_buffer = 0,
        .coyote_time = 0,
        .time = past
    };

    // SET UP ANIMATIONS
    Animation animations[state_count];

    animations[idle] = (Animation){
        .texture = player_idle_texture,
        .number_of_frames = 4,
        .frame_size = 16,
        .first = 0,
        .last = 3,
        .current = 0,
        
        .speed = 0.15,
        .duration_left = 0.1,
        .type = repeating
    };

    animations[going_up] = (Animation){
        .texture = player_going_up_texture,
        .number_of_frames = 3,
        .frame_size = 16,
        .first = 0,
        .last = 2,
        .current = 0,
        
        .speed = 0.15,
        .duration_left = 0.1,
        .type = onetime
    };

    animations[going_down] = (Animation){
        .texture = player_going_down_texture,
        .number_of_frames = 3,
        .frame_size = 16,
        .first = 0,
        .last = 2,
        .current = 0,
        
        .speed = 0.15,
        .duration_left = 0.1,
        .type = repeating
    };

    animations[running] = (Animation){
        .texture = player_running_texture,
        .number_of_frames = 6,
        .frame_size = 16,
        .first = 0,
        .last = 5,
        .current = 0,
        
        .speed = 0.15,
        .duration_left = 0.1,
        .type = repeating
    };

    //Battery
    Battery battery = battery_read();               // [CHANGED] was (Battery){95, BATT_NORMAL}
    TraceLog(LOG_INFO, "GAMEPAD: available=%d name=%s", IsGamepadAvailable(PAD), GetGamepadName(PAD));


    // GAME LOOP
    while (!WindowShouldClose() && scene != SCENE_QUIT){

        if (in_pause_pressed()){
            if (scene == SCENE_PLAYING){
                scene = SCENE_PAUSED;
                menu_selected = MENU_RESUME;
            } else {
                scene = SCENE_PLAYING;
            }
        }

        if (scene == SCENE_PLAYING){
            float dt = fminf(GetFrameTime(), 1.0/30.0);

            //update section
            move_player(&player, dt);
            gravity(&player, dt);
            change_time(&player);

            reset_player(&player, &current_level);

            //after all updates, apply changes
            apply_velocity_x(&player.sprite, dt);
            chceck_collisions_x(&player, current_level.walls, current_level.wall_number); 
            apply_velocity_y(&player.sprite, dt);
            chceck_collisions_y(&player, current_level.walls, current_level.wall_number); 

            // change player state and update animations accordingly
            enum state prev = player.state;
            set_player_state(&player);
            if (player.state != prev)
                animation_reset(&animations[player.state]);
            animation_update(&animations[player.state], dt);

            update_camera(&camera, &player, &current_level);

            //COLLISIONS WITH SCREEN EDGE
            // if (player.sprite.dest_rect.y > GetScreenHeight() - player.sprite.dest_rect.height){
            //     player.sprite.dest_rect.y = GetScreenHeight() - player.sprite.dest_rect.height;
            // }
        }

        volume_up();                                // [ADDED] gamepad: volume was never polled
        volume_down();
        UpdateMusicStream(bg_music);

        battery = battery_read();                   // [CHANGED] result was discarded


        // DRAW 
        BeginDrawing();

        ClearBackground(SKYBLUE);

        for (int i = 0; i < BG_LAYERS; i++)
            draw_bg_layer(current_level.backgrounds[player.time][i], camera, current_level.level_size);

        BeginMode2D(camera);

        // DrawTextureEx(current_level.backgrounds[player.time], (Vector2) {0,0}, 0, 1, RAYWHITE);
        
        Animation* anim = &animations[player.state];
        Rectangle player_frame = animation_frame(anim);
        player_frame.width *= player.sprite.dir;
        DrawTexturePro(anim->texture, player_frame, player.sprite.dest_rect, (Vector2) {0,0}, 0.0, RAYWHITE);
        // draw all the walls and floors   
        for (int i = 0; i < current_level.wall_number; i++){
            if (current_level.walls[i].time == both)
			    DrawRectangleRec(current_level.walls[i].hitbox, GRAY);
            
            if (current_level.walls[i].time == past && player.time == past)
			    DrawRectangleRec(current_level.walls[i].hitbox, GREEN);
            
            if (current_level.walls[i].time == present && player.time == present)
			    DrawRectangleRec(current_level.walls[i].hitbox, ORANGE);
        }
            
        EndMode2D();

        draw_battery(battery_status, battery);      // [CHANGED] moved before pause menu so the overlay dims it
        if (scene == SCENE_PAUSED) draw_pause_menu(&scene, &menu_selected);

        int b = GetGamepadButtonPressed();
        if (b != GAMEPAD_BUTTON_UNKNOWN) TraceLog(LOG_INFO, "GAMEPAD: button %d", b);

        EndDrawing();
    }

    // CLEANUP
    UnloadTexture(player_idle_texture);
    UnloadTexture(player_going_down_texture);
    UnloadTexture(player_going_up_texture);
    UnloadTexture(player_running_texture);

    UnloadTexture(bg_far_present);
    UnloadTexture(bg_far_past);
    UnloadTexture(bg_close_present);
    UnloadTexture(bg_close_past);

    UnloadTexture(battery_status);
    gpio_close();                                   // [ADDED] battery

    UnloadSound(jump_sfx);
    UnloadMusicStream(bg_music);
    CloseAudioDevice();
    
    CloseWindow();
	return 0;
}