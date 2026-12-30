#define FES_IMPLEMENT_MEM
#include "game.h"

FES_CART_META("{\"schema\":1,\"id\":\"org.fes.super-fes-bros\",\"title\":\"Super FES Bros.\","
              "\"author\":\"FES Team\",\"version\":\"0.1.0\",\"save_bytes\":256}");

enum { TITLE, PLAY, PAUSE, FALL, CLEAR, OVER, ENDING };
enum { WIDTH = 104, GOAL = 96, FLOOR = 13, UNIT = 16, SECOND = 60, LIMIT = 150 * SECOND };
typedef struct {
    int x, y, vx, vy;
} Body; /* 1/16 pixel, left edge and feet */
typedef struct {
    int home, span;
    bool dead;
} Enemy;

static int mode, stage, tick, delay, camera, lives, coins, score, high, best;
static Body player, cap;
static bool big, left, grounded, has_cap;
static int grace, buffer, immunity, lift, bump_x, bump_y, bump_time;
static uint8_t map[WIDTH][15];
static Enemy enemies[8];
static int enemy_count;
static const int lifts[] = {26, 69};

static int max(int a, int b) { return a > b ? a : b; }
static int min(int a, int b) { return a < b ? a : b; }
static int wave(int t, int peak) {
    int p = t % (2 * peak);
    return min(p, 2 * peak - p);
}

/* Little-endian SRAM record. Merge the battery record before writing, since
 * loading a state can roll back the cart's copy but never rolls back SRAM. */
typedef struct {
    uint32_t magic, points, reached, check;
} Record;
#define MAGIC UINT32_C(0x31424653)
static uint32_t checksum(Record r) { return r.magic + 31u * r.points + 997u * r.reached; }
static void records(bool store) {
    Record r;
    bool valid = fes_save_read(0, &r, sizeof r) == sizeof r && r.magic == MAGIC &&
                 r.points <= 999999 && r.reached <= 4 && r.check == checksum(r);
    if (valid) {
        high = max(high, (int)r.points);
        best = max(best, (int)r.reached);
    }
    if (!store || (valid && (int)r.points == high && (int)r.reached == best)) return;
    r = (Record){MAGIC, (uint32_t)high, (uint32_t)best, 0};
    r.check = checksum(r);
    OK(fes_save_write(0, &r, sizeof r));
    OK(fes_save_commit());
}
static void award(int points) {
    score = min(score + points, 999999);
    if (score > high) {
        high = score;
        records(true);
    }
}
static void collect(void) {
    award(100);
    if (++coins == 20) {
        coins = 0;
        lives = min(99, lives + 1);
        effect(LIFE);
    } else
        effect(CHIME);
}

/* World coordinates are in attribute cells. Decorations are passable. */
static void row(int x, int y, int n, int id) {
    for (int i = 0; i < n; ++i)
        map[x + i][y] = (uint8_t)id;
}
static void gap(int x, int width) {
    for (int i = x; i < x + width; ++i)
        for (int y = 7; y < FLOOR; ++y)
            if (map[i][y] == SHRUB || (map[i][y] >= RIDGE && map[i][y] <= VALLEY)) map[i][y] = AIR;
    row(x, FLOOR, width, AIR);
    row(x, FLOOR + 1, width, stage == KEEP ? LAVA : AIR);
}
static void pipe_at(int x, int h) {
    for (int y = FLOOR - h; y < FLOOR; ++y)
        map[x][y] = y == FLOOR - h ? RIM : PIPE;
}
static void stairs(int x, int n) {
    for (int i = 0; i < n; ++i)
        row(x + i, FLOOR - 1 - i, n - i, WALL);
}
static void patrol(int x, int span) { enemies[enemy_count++] = (Enemy){x * 16, span * 16, false}; }

static void build_map(void) {
    enemy_count = 0;
    for (int x = 0; x < WIDTH; ++x) {
        for (int y = 2; y < 15; ++y)
            map[x][y] = AIR;
        map[x][FLOOR] = TURF;
        map[x][FLOOR + 1] = ROCK;
        if (x % 5 == 2) map[x][4 + x % 3] = SPARK;
        if (x % 9 == 4 && stage != KEEP) map[x][5 + (x % 4)] = CLOUD;
        if (stage != KEEP) {
            int d = x % 12;
            if (d < 8) {
                int top = 9 + (d < 4 ? 3 - d : d - 4);
                map[x][top] = d < 4 ? RIDGE : SLOPE;
                for (int y = top + 1; y < FLOOR; ++y)
                    map[x][y] = VALLEY;
            } else if (d != 11)
                map[x][12] = SHRUB;
        }
        if (stage != MEADOW) {
            map[x][2] = ROCK;
            if (x % 8 <= 2) map[x][3] = WALL;
            if (stage == KEEP) {
                int d = x % 8;
                if (d == 0 || d == 7) {
                    for (int y = 4; y < FLOOR; ++y)
                        map[x][y] = VALLEY;
                } else {
                    map[x][4 + (d < 4 ? 3 - d : d - 4)] = d < 4 ? RIDGE : SLOPE;
                    if (d == 3) map[x][7] = CLOUD;
                }
            }
        }
    }
    map[6][9] = GIFT;
    map[7][9] = BRICK;
    map[8][9] = BOX;
    if (stage == MEADOW) {
        row(10, 12, 2, COIN);
        patrol(13, 1);
        pipe_at(16, 2);
        gap(23, 3);
        row(22, 9, 5, COIN);
        row(30, 9, 4, BRICK);
        map[32][9] = BOX;
        patrol(37, 1);
        gap(39, 2);
        pipe_at(47, 3);
        row(46, 7, 3, COIN);
        row(53, 9, 3, BRICK);
        map[54][9] = GIFT;
        gap(60, 4);
        row(60, 9, 4, COIN);
        patrol(69, 1);
        pipe_at(71, 2);
        row(76, 12, 3, COIN);
        gap(81, 3);
        stairs(89, 3);
        row(90, 8, 4, COIN);
    } else if (stage == CAVERN) {
        row(9, 12, 6, COIN);
        row(9, 6, 5, ROCK);
        stairs(16, 3);
        gap(19, 3);
        row(18, 7, 6, COIN);
        patrol(29, 2);
        row(27, 8, 5, COIN);
        gap(37, 3);
        gap(42, 3);
        gap(47, 3);
        row(37, 10, 13, COIN);
        row(53, 6, 5, ROCK);
        map[55][9] = GIFT;
        patrol(62, 2);
        stairs(65, 3);
        gap(69, 4);
        row(68, 7, 5, COIN);
        row(76, 9, 4, BRICK);
        map[77][9] = BOX;
        patrol(84, 2);
        gap(87, 3);
        row(86, 9, 4, COIN);
    } else {
        patrol(14, 3);
        gap(22, 11);
        row(26, 7, 3, COIN);
        gap(40, 3);
        row(40, 9, 3, COIN);
        patrol(49, 2);
        pipe_at(52, 2);
        row(56, 9, 3, BRICK);
        map[57][9] = GIFT;
        gap(65, 11);
        row(69, 7, 3, COIN);
        patrol(81, 3);
        gap(85, 4);
        row(85, 9, 4, COIN);
    }
    for (int y = 6; y < FLOOR; ++y)
        map[GOAL][y] = POLE;
    map[GOAL][6] = FLAG;
}

static void text(int x, int y, const char* s) {
    while (*s) {
        OK(fes_bg_set_tile(0, x, y, *s - 32));
        ++x;
        ++s;
    }
}
static void number(int x, int y, int n, int digits) {
    while (digits) {
        --digits;
        OK(fes_bg_set_tile(0, x + digits, y, '0' - 32 + n % 10));
        n /= 10;
    }
}
static void hud(void) {
    /* Row zero and the gold rule are static, written on stage entry. */
    number(2, 1, score, 6);
    number(10, 1, coins, 2);
    text(16, 1, "1-");
    number(18, 1, stage + 1, 1);
    number(22, 1, (LIMIT - tick + 59) / 60, 3);
    number(28, 1, lives, 2);
    text(2, 2, "HI");
    number(5, 2, high, 6);
    text(15, 2, "BEST");
    if (best == 4)
        text(20, 2, "ALL");
    else {
        text(20, 2, "1-");
        number(22, 2, best, 1);
    }
    text(25, 2,
         mode == PAUSE   ? "PAUSE"
         : mode == CLEAR ? "CLEAR"
         : mode == FALL  ? "MISS "
         : big           ? "WINGS"
                         : "     ");
}

static void cell(int x, int y, int id, int pal) {
    int nt = x / 16 % 2;
    OK(fes_bg_set_attr(nt, x % 16, y, pal));
    for (int i = 0; i < 4; ++i)
        OK(fes_bg_set_tile(nt, x % 16 * 2 + i % 2, y * 2 + i / 2, id + i));
}
static void paint(int x, int y) {
    int id = map[x][y];
    int pal = id == CLOUD || id == SPARK || (id >= RIDGE && id <= VALLEY) ? 3
              : id == BRICK || id == SPENT || id == FLAG || id >= COIN    ? 2
                                                                          : 1;
    cell(x, y, id, pal);
}
static void column(int x) {
    for (int y = 2; y < 15; ++y)
        paint(x, y);
}
static void follow(void) {
    int next = min((WIDTH - 16) * 16, max(camera, player.x / UNIT - 96));
    if (next / 16 != camera / 16 && next / 16 + 16 < WIDTH) column(next / 16 + 16);
    camera = next;
    OK(fes_raster_set_split(0, 32, camera, 0));
}

/* Allocate whole rows of a metasprite, dropping low-priority decorations
 * before exceeding the real eight sprites per scanline. */
static int oam;
static uint8_t lines[240];
static void sprites_begin(void) {
    OK(fes_spr_clear_all());
    oam = 0;
    for (int i = 0; i < 240; ++i)
        lines[i] = 0;
}
static void strip(int x, int y, int tile, int pal, bool flip, int count) {
    if (y < 32 || y >= 240 || oam + count > 64 || x >= 256 || x + 8 * count <= 0) return;
    for (int i = y; i < min(y + 8, 240); ++i)
        if (lines[i] + count > 8) return;
    for (int i = y; i < min(y + 8, 240); ++i)
        lines[i] += (uint8_t)count;
    for (int i = 0; i < count; ++i) {
        int sx = x + i * 8;
        if (sx < 0 || sx >= 256) continue;
        int pattern = tile + ((flip ? count - 1 - i : i) % 2);
        OK(fes_spr_set(oam, sx, y, pattern, pal, flip ? FES_SPR_FLIP_H : 0));
        ++oam;
    }
}
static void actor(int x, int y, int tile, int pal, bool flip) {
    strip(x, y - 16, tile, pal, flip, 2);
    strip(x, y - 8, tile + 2, pal, flip, 2);
}

static void card(int screen) {
    mode = screen;
    delay = 0;
    records(false);
    OK(fes_bgm_stop());
    OK(fes_raster_set_split(0, -1, 0, 0));
    OK(fes_video_set_mask(FES_MASK_SHOW_BG | FES_MASK_SHOW_SPRITES));
    theme(MEADOW);
    OK(fes_pal_set_backdrop(0x02));
    OK(fes_bg_clear(0, AIR, 0));
    for (int i = 0; i < 16; ++i) {
        cell(i, 13, TURF, 1);
        cell(i, 14, ROCK, 1);
        if (i % 4 == 0 && i != 8) cell(i, 12, SHRUB, 1);
        if (i % 3 == 1) cell(i, i % 2, SPARK, 3);
    }
    OK(fes_chr_map_1k(2, 16));
    OK(fes_chr_map_1k(3, 17));
    /* Indices into the title alphabet SUPERFBO. */
    static const int logo[] = {0, 1, 2, 3, 4, 5, 3, 0, -1, 6, 4, 7, 0, 8};
    for (int i = 0; i < 14; ++i) {
        if (logo[i] < 0) continue;
        int x = i < 5 ? 9 + i * 3 : 3 + (i - 5) * 3;
        int y = i < 5 ? 5 : 9;
        for (int n = 0; n < 9; ++n)
            OK(fes_bg_set_tile(0, x + n % 3, y + n / 3, LOGO + logo[i] * 9 + n));
    }
    text(5, 18, "                       ");
    text(10, 15,
         screen == TITLE    ? "PRESS START"
         : screen == ENDING ? "ALL CLEAR!!"
                            : " GAME OVER ");
    text(6, 18, screen == TITLE ? "HI" : "SCORE");
    number(12, 18, screen == TITLE ? high : score, 6);
    text(19, 18, "BEST");
    if (!best)
        text(24, 18, "---");
    else if (best == 4)
        text(24, 18, "ALL");
    else {
        text(24, 18, "1-");
        number(26, 18, best, 1);
    }
    if (screen == ENDING) text(9, 21, "START TO REPLAY");
    if (screen == TITLE) text(8, 21, "A JUMP    B DASH");
}

static void begin(int world) {
    mode = PLAY;
    stage = world;
    best = max(best, stage + 1);
    records(true);
    tick = camera = immunity = buffer = bump_time = 0;
    lift = -1;
    grace = 5;
    grounded = true;
    has_cap = left = false;
    player = (Body){32 * UNIT, FLOOR * 16 * UNIT, 0, 0};
    build_map();
    theme(stage);
    animate(0);
    OK(fes_video_set_mask(FES_MASK_SHOW_BG | FES_MASK_SHOW_SPRITES | FES_MASK_CLIP_BG_LEFT |
                          FES_MASK_CLIP_SPRITES_LEFT));
    OK(fes_bg_clear(0, 0, 0));
    OK(fes_bg_clear(1, 0, 0));
    OK(fes_chr_map_1k(3, 3));
    const char* labels = "SCORE  COINS WORLD TIME LIVES";
    for (int i = 0; labels[i]; ++i)
        OK(fes_bg_set_tile(0, 2 + i, 0, 192 + labels[i] - 32));
    for (int i = 0; i < 32; ++i)
        OK(fes_bg_set_tile(0, i, 3, 255));
    for (int x = 0; x <= 16; ++x)
        column(x);
    follow();
    OK(fes_bgm_play(stage, 1));
}

static bool solid(int x, int y) {
    if (x < 0 || x >= WIDTH || y < 2) return true;
    if (y >= 15) return false;
    int id = map[x][y];
    return (id >= TURF && id <= RIM) || id == WALL || id == GIFT || id == BOX;
}
static bool blocked(int x, int y, int height) {
    for (int r = (y - height) / 16; r <= (y - 1) / 16; ++r)
        if (solid((x + 2) / 16, r) || solid((x + 13) / 16, r)) return true;
    return false;
}

static void hit(int x, int y) {
    int id = map[x][y];
    if (id == BOX || id == GIFT) {
        map[x][y] = SPENT;
        if (id == BOX)
            collect();
        else {
            has_cap = true;
            cap = (Body){x * 16 * UNIT, y * 16 * UNIT, UNIT, 0};
            effect(RISE);
        }
    } else if (id == BRICK) {
        map[x][y] = AIR;
        award(50);
        effect(BREAK);
    } else
        return;
    paint(x, y);
    bump_time = 14;
    bump_x = x * 16;
    bump_y = y * 16;
}

static int platform(int n, int time) { return 168 + wave(time + 36 * n, 40); }
static int enemy_x(int n) {
    Enemy e = enemies[n];
    return e.home - e.span + wave(tick / (stage == KEEP ? 1 : 2) + n * 27, e.span * 2);
}
static const int vents[] = {41, 87};
static int fire_y(int n) {
    int t = (tick + 43 * n) % 114 - 38;
    return 172 + t * t / 16;
}

/* Sweep by pixel on each axis; fractional remainders stay in the body.
 * A lift is one-way: only crossing its top from above counts as landing. */
static void move(Body* b, int h, bool hero) {
    int x = b->x / UNIT, y = b->y / UNIT;
    int dir = b->vx > 0 ? 1 : -1;
    int target = b->x + b->vx;
    int bound = camera + 8;
    if (hero && target < bound * UNIT) {
        target = bound * UNIT;
        b->vx = 0;
    }
    while (x != target / UNIT) {
        if (blocked(x + dir, y, h)) {
            target = x * UNIT;
            b->vx = hero ? 0 : -b->vx;
            break;
        }
        x += dir;
    }
    b->x = target;
    dir = b->vy > 0 ? 1 : -1;
    target = b->y + b->vy;
    while (y != target / UNIT) {
        if (blocked(x, y + dir, h)) {
            if (hero && dir < 0 && y > h + 32) {
                int row_y = (y - h - 1) / 16;
                int col = (x + 8) / 16;
                if (!solid(col, row_y)) col = (x + (x % 16 < 8 ? 13 : 2)) / 16;
                hit(col, row_y);
            }
            if (hero && dir > 0) grounded = true;
            target = y * UNIT;
            b->vy = 0;
            break;
        }
        y += dir;
    }
    if (hero && stage == KEEP && dir > 0) {
        for (int i = 0; i < 2; ++i) {
            int px = lifts[i] * 16;
            int top = platform(i, tick);
            if (x + 13 >= px && x + 2 < px + 48 && b->y <= platform(i, tick - 1) * UNIT &&
                target >= top * UNIT) {
                target = top * UNIT;
                grounded = true;
                lift = i;
                b->vy = 0;
            }
        }
    }
    b->y = target;
}

static void die(void) {
    --lives;
    big = false;
    mode = FALL;
    delay = 50;
    OK(fes_bgm_stop());
    effect(MISS);
}
static void damage(void) {
    if (immunity || mode != PLAY) return;
    if (!big)
        die();
    else {
        big = false;
        immunity = 100;
        effect(HURT);
    }
}
static bool touches(int x, int feet) {
    int dx = player.x / UNIT - x, dy = player.y / UNIT - feet;
    return dx > -12 && dx < 12 && dy > -15 && dy < (big ? 23 : 15);
}
static void items(int x, int feet, int h) {
    for (int c = (x + 2) / 16; c <= (x + 13) / 16; ++c) {
        for (int r = (feet - h) / 16; r <= min((feet - 1) / 16, 14); ++r) {
            if (map[c][r] == COIN) {
                map[c][r] = AIR;
                paint(c, r);
                collect();
            }
        }
    }
    if (!has_cap) return;
    cap.vy = min(cap.vy + 5, 112);
    move(&cap, 16, false);
    if (cap.x / UNIT < camera - 16 || cap.y / UNIT >= 240)
        has_cap = false;
    else if (touches(cap.x / UNIT, cap.y / UNIT) && !blocked(x, feet, 24)) {
        has_cap = false;
        big = true;
        effect(GROW);
        award(500);
    }
}
static void hazards(int old_feet) {
    for (int i = 0; i < enemy_count; ++i) {
        if (!enemies[i].dead && touches(enemy_x(i), FLOOR * 16)) {
            if (player.vy >= 0 && old_feet <= FLOOR * 16 - 11) {
                enemies[i].dead = true;
                player.vy = -68;
                grounded = false;
                grace = 0;
                award(200);
                effect(STOMP);
            } else
                damage();
        }
    }
    if (stage == KEEP)
        for (int i = 0; i < 2; ++i)
            if (touches(vents[i] * 16, fire_y(i))) damage();
}

static void play(void) {
    if (++tick >= LIMIT) {
        die();
        return;
    }
    if (immunity) --immunity;
    if (bump_time) --bump_time;
    int input = fes_btn_held(0);
    int axis = !!(input & FES_BTN_RIGHT) - !!(input & FES_BTN_LEFT);
    int speed = axis * (input & FES_BTN_B ? 48 : 30);
    if (axis) left = axis < 0;
    int accel = axis ? 4 : 5;
    player.vx += max(-accel, min(accel, speed - player.vx));
    if (fes_pressed(0, FES_BTN_A)) buffer = 6;
    if (grounded) grace = 5;
    if (buffer && grace) {
        buffer = grace = 0;
        player.vy = -108;
        lift = -1;
        effect(JUMP);
    }
    if (buffer) --buffer;
    if (grace) --grace;
    if (!(input & FES_BTN_A) && player.vy < -48) player.vy = -48;
    player.vy = min(player.vy + 5, 112);
    int old_feet = player.y / UNIT;
    if (grounded && player.vy > 0)
        player.vy = lift >= 0 ? 2 * UNIT : UNIT; /* Track a descending platform too. */
    lift = -1;
    grounded = false;
    int h = big ? 24 : 16;
    move(&player, h, true);
    int x = player.x / UNIT, feet = player.y / UNIT;
    if (feet >= 240 || (feet >= 224 && stage == KEEP)) {
        die();
        return;
    }
    items(x, feet, h);
    hazards(old_feet);
    follow();
    if (mode == PLAY && x + 8 >= GOAL * 16) {
        mode = CLEAR;
        delay = 90;
        best = max(best, stage + 2);
        award(1000 + (LIMIT - tick) / 60 * 10);
        records(true);
        OK(fes_bgm_play(FANFARE, 0));
        effect(VICTORY);
    }
}

static void draw(void) {
    sprites_begin();
    hud();
    animate(tick);
    int x = player.x / UNIT - camera;
    int feet = player.y / UNIT;
    if (mode == FALL) feet += (delay - 36) * (delay - 36) / 4 - 49;
    if ((immunity & 4) == 0) {
        int pose = !grounded ? LEAP : player.vx && (tick & 4) ? STRIDE : RUN;
        actor(x, feet, pose, big ? 1 : 0, left);
        if (big) strip(x, feet - 24, WINGS, 1, left, 2);
    }
    if (stage == KEEP) {
        for (int i = 0; i < 2; ++i) {
            strip(lifts[i] * 16 - camera, platform(i, tick), LIFT, 3, false, 6);
            actor(vents[i] * 16 - camera, fire_y(i), FIRE, 3, false);
        }
    }
    for (int i = 0; i < enemy_count; ++i)
        if (!enemies[i].dead)
            actor(enemy_x(i) - camera, FLOOR * 16, (tick & 8) ? CLAW : CRAB, 2, false);
    if (has_cap) actor(cap.x / UNIT - camera, cap.y / UNIT, CAP, 1, false);
    if (bump_time) {
        int t = 14 - bump_time;
        for (int i = -1; i <= 1; i += 2)
            strip(bump_x - camera + 4 + i * t, bump_y - 8 - t * (14 - t) / 3, STAR, 3, false, 1);
    }
    if (mode == CLEAR) {
        int y = 6 + (90 - delay) / 12;
        if (y <= 12 && (90 - delay) % 12 == 0) {
            if (y > 6) cell(GOAL, y - 1, POLE, 1);
            cell(GOAL, y, FLAG, 2);
        }
        for (int i = 0; i < 10; ++i)
            strip(12 + i * 24, 48 + (90 - delay + i * 17) % 110, STAR, 3, false, 1);
    }
}

FES_EXPORT(fes_init) void fes_init(void) {
    load_art();
    load_sound();
    card(TITLE);
}
FES_EXPORT(fes_update) void fes_update(void) {
    bool start = fes_pressed(0, FES_BTN_START);
    if (mode == TITLE || mode == ENDING || mode == OVER) {
        if (mode == OVER) {
            if (start || ++delay >= 150) card(TITLE);
        } else if (start) {
            lives = 3;
            coins = score = 0;
            big = false;
            begin(MEADOW);
        }
    } else if (mode == CLEAR) {
        if (--delay == 0) {
            if (stage == KEEP)
                card(ENDING);
            else
                begin(stage + 1);
        }
    } else if (mode == FALL) {
        if (--delay == 0) {
            if (lives)
                begin(stage);
            else
                card(OVER);
        }
    } else if (start) {
        mode = mode == PLAY ? PAUSE : PLAY;
        OK(fes_bgm_pause(mode == PAUSE));
    } else if (mode == PLAY)
        play();

    if (mode == TITLE || mode == ENDING || mode == OVER) {
        sprites_begin();
        int t = (int)(fes_frame_count() % 96);
        actor(120, 208 - wave(t, 48) / 8, LEAP, 0, false);
        strip(120, 184 - wave(t, 48) / 8, WINGS, 0, false, 2);
        strip(64, 119, STAR, 3, false, 1);
        strip(184, 119, STAR, 3, false, 1);
    } else
        draw();
}
