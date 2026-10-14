/* Chunk-crossing contract (P0, missao de consolidacao).
 *
 * Enquanto o terreno necessario ao movimento nao esta pronto, o jogador (a
 * pe ou embarcado) segura na borda: nunca entra em queda artificial por
 * ausencia de dados, nunca recebe dano exclusivamente pela transicao, e a
 * movimentacao retoma quando o chunk fica pronto. Leitura fora da janela
 * nunca e tratada como ar (mundo: UNLOADED; jogo: bedrock fantasma que
 * bloqueia em vez de deixar cair), e dano de sufocamento exige celula
 * residente — desconhecido nao e solido.
 *
 * Cenario: mundo real (worldgen de entrega) com arenas planas flutuantes
 * que isolam o streaming do relevo; deslocamento via game_update com o
 * passo fixo de 1/60 e 1 unidade de streaming por frame (pior caso do loop
 * vivo, sem o catch-up de 3x). Falha de geracao e coberta no nivel do
 * mundo (fixture com gerador que falha) mais a espera indefinida segura
 * no nivel do jogo.
 */
#include "game.h"
#include "world.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define SEED 0x51ed2701u
#define DT (1.0f / 60.0f)
#define FLOOR_Y 110

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static void drain(Game *game) {
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) return;
    }
}

static void new_game(Game *game) {
    memset(game, 0, sizeof(*game));
    if (!game_alloc(game)) {
        (void)fputs("game_alloc failed\n", stderr);
        exit(2);
    }
    if (!game_new_world(game, SEED)) {
        (void)fputs("game_new_world failed\n", stderr);
        exit(2);
    }
    drain(game);
    game->game_mode = GAME_MODE_SURVIVAL;
    mobs_init(&game->mobs, 0);
}

/* Plataforma plana de pedra com ar acima (isola o relevo real). */
static void build_platform(Game *game, int x0, int x1, int z0, int z1,
                           int floor_y) {
    for (int x = x0; x <= x1; ++x)
        for (int z = z0; z <= z1; ++z) {
            (void)game_set_block(game, x, floor_y, z, BLOCK_STONE);
            for (int y = floor_y + 1; y <= floor_y + 6; ++y)
                (void)game_set_block(game, x, y, z, BLOCK_AIR);
        }
    drain(game);
}

static void stand_on(Game *game, float x, float z, int floor_y, float yaw) {
    game->x = x;
    game->z = z;
    game->y = (float)(floor_y + 1) + PLAYER_EYE_HEIGHT;
    game->yaw = yaw;
    game->pitch = 0.0f;
    game->grounded = 1;
    game->vertical_velocity = 0.0f;
    game->fall_start_y = 0.0f;
    game->health = MAX_PLAYER_HEALTH;
}

/* Desloca a janela para o lado oposto ao destino e volta, sem drenar a
   volta: o destino (e so ele, mais a faixa vizinha) volta a LOADING, e a
   coluna sob o jogador segue READY. O chamador confirma o destino
   nao-pronto. */
static void force_dst_unready(Game *game, int dst_cx, int dst_cz) {
    int evict_cx = 27, evict_cz = 27;
    if (dst_cx > 27) evict_cx = 25;
    else if (dst_cx < 27) evict_cx = 29;
    if (dst_cz > 27) evict_cz = 25;
    else if (dst_cz < 27) evict_cz = 29;
    world_request_window(game->world, evict_cx, evict_cz);
    drain(game);
    world_request_window(game->world, 27, 27);
}

static float feet_of(const Game *game) {
    return game->y - PLAYER_EYE_HEIGHT;
}

/* Um caso de caminhada: segura com destino nao-pronto, depois retoma. */
static int walk_case(const char *name, float sx, float sz, float yaw,
                     uint32_t held, int dst_cx, int dst_cz) {
    Game game;
    new_game(&game);
    build_platform(&game, 400, 472, 400, 472, FLOOR_Y);
    stand_on(&game, sx, sz, FLOOR_Y, yaw);
    force_dst_unready(&game, dst_cx, dst_cz);
    CHECK(!world_chunk_is_ready(game.world, dst_cx, dst_cz));

    int held_frames = 0;
    for (int f = 0; f < 220; ++f) {
        const int dst_ready =
            world_chunk_is_ready(game.world, dst_cx, dst_cz);
        const int pcx = ((int)floorf(game.x)) >> 4;
        const int pcz = ((int)floorf(game.z)) >> 4;
        if (pcx == dst_cx && pcz == dst_cz && !dst_ready) {
            (void)fprintf(stderr, "%s: entrou no chunk (%d,%d) nao-pronto\n",
                          name, dst_cx, dst_cz);
            game_free(&game);
            return 1;
        }
        if (feet_of(&game) < (float)(FLOOR_Y + 1) - 0.5f) {
            (void)fprintf(stderr, "%s: queda artificial (feet=%.2f)\n", name,
                          feet_of(&game));
            game_free(&game);
            return 1;
        }
        if (game.health != MAX_PLAYER_HEALTH) {
            (void)fprintf(stderr, "%s: dano na espera (hp=%d)\n", name,
                          game.health);
            game_free(&game);
            return 1;
        }
        if (!game.grounded) {
            (void)fprintf(stderr, "%s: perdeu o chao na espera\n", name);
            game_free(&game);
            return 1;
        }
        if (game.loading_window) ++held_frames;
        game_update(&game, held, 0, DT);
        if (game_load_progress(&game) == WORLD_STEP_ERROR) break;
    }
    if (held_frames == 0) {
        (void)fprintf(stderr, "%s: gate nunca segurou (esperava espera)\n",
                      name);
        game_free(&game);
        return 1;
    }
    /* Retomada: drena e atravessa de verdade, sem dano e com o chao. */
    drain(&game);
    CHECK(world_chunk_is_ready(game.world, dst_cx, dst_cz));
    for (int f = 0; f < 400; ++f) {
        game_update(&game, held, 0, DT);
        if (game_load_progress(&game) == WORLD_STEP_ERROR) break;
        if ((((int)floorf(game.x)) >> 4) == dst_cx &&
            (((int)floorf(game.z)) >> 4) == dst_cz)
            break;
    }
    CHECK((((int)floorf(game.x)) >> 4) == dst_cx);
    CHECK((((int)floorf(game.z)) >> 4) == dst_cz);
    CHECK(game.health == MAX_PLAYER_HEALTH);
    CHECK(game.grounded);
    if (fabsf(feet_of(&game) - (float)(FLOOR_Y + 1)) > 0.5f) {
        (void)fprintf(stderr, "%s: pe invalido apos cruzar (feet=%.2f)\n",
                      name, feet_of(&game));
        game_free(&game);
        return 1;
    }
    game_free(&game);
    return 0;
}

/* Queda com deriva horizontal sobre a borda nao-pronta: o horizontal
   segura, o vertical pousa no suporte residente, sem dano. */
static int test_falling_cross(void) {
    Game game;
    new_game(&game);
    build_platform(&game, 400, 472, 400, 472, FLOOR_Y);
    stand_on(&game, 447.5f, 440.5f, FLOOR_Y, (float)(M_PI / 2.0));
    /* 2.5 blocos acima da plataforma, caindo. */
    game.y += 2.5f;
    game.grounded = 0;
    game.vertical_velocity = 0.0f;
    force_dst_unready(&game, 28, 27);
    CHECK(!world_chunk_is_ready(game.world, 28, 27));
    const float x0 = game.x;
    /* Streaming parado durante a queda: o destino nunca fica pronto aqui,
       entao qualquer deriva seria para o desconhecido. */
    for (int f = 0; f < 120; ++f) {
        const int pcx = ((int)floorf(game.x)) >> 4;
        if (pcx == 28) {
            (void)fputs("falling: deriva entrou no chunk nao-pronto\n",
                        stderr);
            game_free(&game);
            return 1;
        }
        if (game.health != MAX_PLAYER_HEALTH) {
            (void)fputs("falling: dano na travessia caindo\n", stderr);
            game_free(&game);
            return 1;
        }
        game_update(&game, INPUT_FORWARD, 0, DT);
        if (game.grounded) break;
    }
    CHECK(game.grounded);
    CHECK(game.health == MAX_PLAYER_HEALTH);
    if (fabsf(feet_of(&game) - (float)(FLOOR_Y + 1)) > 0.5f) {
        (void)fprintf(stderr, "falling: pouso invalido (feet=%.2f)\n",
                      feet_of(&game));
        game_free(&game);
        return 1;
    }
    /* Segurado na borda: deriva residual abaixo de meio bloco. */
    if (fabsf(game.x - x0) > 0.5f) {
        (void)fprintf(stderr, "falling: deriva excessiva (dx=%.2f)\n",
                      game.x - x0);
        game_free(&game);
        return 1;
    }
    game_free(&game);
    return 0;
}

/* Precipicio real revelado pela transicao: segura sem dano artificial;
   depois de pronto, a queda e real e o dano e legitimo (sem invencibilidade
   paliativa). */
static int test_precipice(void) {
    Game game;
    new_game(&game);
    /* Nivel alto ate x=447, nivel 6 abaixo a partir de x=448. */
    build_platform(&game, 400, 447, 400, 472, FLOOR_Y);
    build_platform(&game, 448, 472, 400, 472, FLOOR_Y - 6);
    stand_on(&game, 446.5f, 440.5f, FLOOR_Y, (float)(M_PI / 2.0));
    force_dst_unready(&game, 28, 27);
    CHECK(!world_chunk_is_ready(game.world, 28, 27));
    /* Streaming parado na espera: o precipicio segue desconhecido. */
    for (int f = 0; f < 120; ++f) {
        const int pcx = ((int)floorf(game.x)) >> 4;
        if (pcx == 28) {
            (void)fputs("precipice: caiu no desconhecido\n", stderr);
            game_free(&game);
            return 1;
        }
        if (game.health != MAX_PLAYER_HEALTH) {
            (void)fputs("precipice: dano artificial na espera\n", stderr);
            game_free(&game);
            return 1;
        }
        if (!game.grounded) {
            (void)fputs("precipice: perdeu o chao na espera\n", stderr);
            game_free(&game);
            return 1;
        }
        game_update(&game, INPUT_FORWARD, 0, DT);
    }
    drain(&game);
    for (int f = 0; f < 600; ++f) {
        game_update(&game, INPUT_FORWARD, 0, DT);
        if (game_load_progress(&game) == WORLD_STEP_ERROR) break;
        if (game.grounded &&
            fabsf(feet_of(&game) - (float)(FLOOR_Y - 6 + 1)) < 0.5f)
            break;
    }
    CHECK(game.grounded);
    if (fabsf(feet_of(&game) - (float)(FLOOR_Y - 6 + 1)) > 0.5f) {
        (void)fprintf(stderr, "precipice: pouso errado (feet=%.2f)\n",
                      feet_of(&game));
        game_free(&game);
        return 1;
    }
    /* O dano de queda e liquidado no survival do frame seguinte ao pouso. */
    for (int f = 0; f < 5; ++f) {
        game_update(&game, 0, 0, DT);
        if (game_load_progress(&game) == WORLD_STEP_ERROR) break;
    }
    /* Queda real de 6: ceil(6-3) = 3 de dano legitimo. */
    CHECK(game.health == MAX_PLAYER_HEALTH - 3);
    game_free(&game);
    return 0;
}

/* Espera indefinida com streaming parado: segura, sem queda, sem dano. */
static int test_indefinite_hold(void) {
    Game game;
    new_game(&game);
    build_platform(&game, 400, 472, 400, 472, FLOOR_Y);
    stand_on(&game, 447.5f, 440.5f, FLOOR_Y, (float)(M_PI / 2.0));
    force_dst_unready(&game, 28, 27);
    CHECK(!world_chunk_is_ready(game.world, 28, 27));
    for (int f = 0; f < 300; ++f) {
        /* Sem game_load_progress: streaming parado. */
        game_update(&game, INPUT_FORWARD, 0, DT);
        const int pcx = ((int)floorf(game.x)) >> 4;
        if (pcx == 28) {
            (void)fputs("hold: atravessou com streaming parado\n", stderr);
            game_free(&game);
            return 1;
        }
        if (feet_of(&game) < (float)(FLOOR_Y + 1) - 0.5f ||
            game.health != MAX_PLAYER_HEALTH || !game.grounded) {
            (void)fputs("hold: estado invalido na espera\n", stderr);
            game_free(&game);
            return 1;
        }
    }
    CHECK(game.loading_window);
    game_free(&game);
    return 0;
}

/* Sufocamento exige celula residente: olho no desconhecido nao sangra. */
static int test_suffocation_unknown(void) {
    Game game;
    new_game(&game);
    build_platform(&game, 400, 472, 400, 472, FLOOR_Y);
    stand_on(&game, 440.5f, 440.5f, FLOOR_Y, 0.0f);
    drain(&game);
    /* Esvazia a janela sob os pes (olho incluso), sem drenar de volta. */
    world_request_window(game.world, 40, 40);
    CHECK(!world_chunk_is_ready(game.world, 27, 27));
    for (int f = 0; f < 130; ++f) {
        game_update(&game, 0, 0, DT);
        if (game.health != MAX_PLAYER_HEALTH) {
            (void)fprintf(stderr,
                          "suffocation: dano com olho no desconhecido (f=%d)\n",
                          f);
            game_free(&game);
            return 1;
        }
    }
    world_request_window(game.world, 27, 27);
    drain(&game);
    CHECK(game.health == MAX_PLAYER_HEALTH);
    game_free(&game);
    return 0;
}

/* Controle positivo do sufocamento: pedra residente no olho machuca. */
static int test_suffocation_real(void) {
    Game game;
    new_game(&game);
    build_platform(&game, 400, 472, 400, 472, FLOOR_Y);
    stand_on(&game, 440.5f, 440.5f, FLOOR_Y, 0.0f);
    const int ex = (int)floorf(game.x);
    const int ey = (int)floorf(game.y);
    const int ez = (int)floorf(game.z);
    CHECK(game_set_block(&game, ex, ey, ez, BLOCK_STONE) ==
          WORLD_ACCESS_OK);
    for (int f = 0; f < 40; ++f) {
        game_update(&game, 0, 0, DT);
        if (game_load_progress(&game) == WORLD_STEP_ERROR) break;
    }
    /* 40 frames = 0.66 s: exatamente 1 batida de 0.5 s. */
    CHECK(game.health == MAX_PLAYER_HEALTH - 1);
    game_free(&game);
    return 0;
}

/* Ida e volta: atravessa, retorna, pose valida, sem dano. */
static int test_return_trip(void) {
    Game game;
    new_game(&game);
    build_platform(&game, 400, 472, 400, 472, FLOOR_Y);
    stand_on(&game, 447.5f, 440.5f, FLOOR_Y, (float)(M_PI / 2.0));
    drain(&game);
    for (int f = 0; f < 400; ++f) {
        game_update(&game, INPUT_FORWARD, 0, DT);
        if (game_load_progress(&game) == WORLD_STEP_ERROR) break;
        if ((((int)floorf(game.x)) >> 4) == 28) break;
    }
    CHECK((((int)floorf(game.x)) >> 4) == 28);
    game.yaw = (float)(-M_PI / 2.0);
    for (int f = 0; f < 400; ++f) {
        game_update(&game, INPUT_FORWARD, 0, DT);
        if (game_load_progress(&game) == WORLD_STEP_ERROR) break;
        if ((((int)floorf(game.x)) >> 4) == 27) break;
    }
    CHECK((((int)floorf(game.x)) >> 4) == 27);
    CHECK(game.grounded);
    CHECK(game.health == MAX_PLAYER_HEALTH);
    if (fabsf(feet_of(&game) - (float)(FLOOR_Y + 1)) > 0.5f) {
        game_free(&game);
        return 1;
    }
    game_free(&game);
    return 0;
}

/* Edicao no destino sobrevive a despejo e retorno (via flush da janela). */
static int test_edit_persistence(void) {
    Game game;
    new_game(&game);
    build_platform(&game, 400, 472, 400, 472, FLOOR_Y);
    stand_on(&game, 447.5f, 440.5f, FLOOR_Y, (float)(M_PI / 2.0));
    drain(&game);
    for (int f = 0; f < 400; ++f) {
        game_update(&game, INPUT_FORWARD, 0, DT);
        if (game_load_progress(&game) == WORLD_STEP_ERROR) break;
        if (game.x >= 450.0f) break;
    }
    CHECK(game.x >= 450.0f);
    CHECK(game_set_block(&game, 452, FLOOR_Y + 1, 440, BLOCK_BRICKS) ==
          WORLD_ACCESS_OK);
    CHECK(game_set_meta(&game, 452, FLOOR_Y + 1, 440, 7) ==
          WORLD_ACCESS_OK);
    drain(&game);
    CHECK(world_dirty_count(game.world) == 0);
    /* Despeja longe e volta: a edicao volta do armazenamento. */
    world_request_window(game.world, 40, 40);
    drain(&game);
    CHECK(!world_chunk_is_ready(game.world, 28, 27));
    world_request_window(game.world, 27, 27);
    drain(&game);
    uint8_t id = 0, meta = 0;
    CHECK(world_get_block(game.world, 452, FLOOR_Y + 1, 440, &id) ==
          WORLD_ACCESS_OK && id == BLOCK_BRICKS);
    CHECK(world_get_meta(game.world, 452, FLOOR_Y + 1, 440, &meta) ==
          WORLD_ACCESS_OK && meta == 7);
    game_free(&game);
    return 0;
}

/* Borda exata do chunk com destino pronto: atravessa sem falsa espera. */
static int test_exact_border_ready(void) {
    Game game;
    new_game(&game);
    build_platform(&game, 400, 472, 400, 472, FLOOR_Y);
    stand_on(&game, 448.0f, 440.5f, FLOOR_Y, (float)(M_PI / 2.0));
    drain(&game);
    CHECK(world_chunk_is_ready(game.world, 28, 27));
    for (int f = 0; f < 60; ++f) {
        game_update(&game, INPUT_FORWARD, 0, DT);
        if (game_load_progress(&game) == WORLD_STEP_ERROR) break;
    }
    CHECK(game.x > 448.0f);
    CHECK(game.health == MAX_PLAYER_HEALTH);
    game_free(&game);
    return 0;
}

/* Coordenadas negativas / borda do mapa: fora e parede, nunca ar. */
static int test_negative_and_map_edge(void) {
    Game game;
    new_game(&game);
    /* Fora do mundo nao e ar: UNLOADED/OUTSIDE viram bedrock no jogo. */
    CHECK(game_block(&game, -1, 60, 440) == BLOCK_BEDROCK);
    CHECK(game_block(&game, 440, 60, -1) == BLOCK_BEDROCK);
    {
        uint8_t v = 0;
        CHECK(world_get_block(game.world, -1, 60, 440, &v) ==
              WORLD_ACCESS_OUTSIDE);
    }
    /* Borda oeste do mapa: o gate segura antes do fora. */
    build_platform(&game, 0, 40, 400, 444, FLOOR_Y);
    world_request_window(game.world, 2, 27);
    drain(&game);
    stand_on(&game, 1.5f, 440.5f, FLOOR_Y, (float)(-M_PI / 2.0));
    for (int f = 0; f < 120; ++f) {
        game_update(&game, INPUT_FORWARD, 0, DT);
        if (game_load_progress(&game) == WORLD_STEP_ERROR) break;
        if (game.x < 0.0f || game.health != MAX_PLAYER_HEALTH) {
            (void)fprintf(stderr, "map-edge: x=%.2f hp=%d\n", game.x,
                          game.health);
            game_free(&game);
            return 1;
        }
    }
    CHECK(game.x >= 0.0f);
    CHECK(game.health == MAX_PLAYER_HEALTH);
    game_free(&game);
    return 0;
}

/* Barco rapido contra a borda nao-pronta: segura, sem shatter; retoma. */
static int test_boat_hold(void) {
    Game game;
    new_game(&game);
    for (int x = 432; x <= 471; ++x)
        for (int z = 439; z <= 441; ++z) {
            (void)game_set_block(&game, x, FLOOR_Y - 1, z, BLOCK_STONE);
            (void)game_set_block(&game, x, FLOOR_Y, z, BLOCK_WATER);
            (void)game_set_block(&game, x, FLOOR_Y + 1, z, BLOCK_AIR);
            (void)game_set_block(&game, x, FLOOR_Y + 2, z, BLOCK_AIR);
        }
    drain(&game);
    game.vehicles[0].x = 447.0f;
    game.vehicles[0].y = (float)(FLOOR_Y + 1);
    game.vehicles[0].z = 440.5f;
    game.vehicles[0].vx = 6.0f;
    game.vehicles[0].vz = 0.0f;
    game.vehicles[0].kind = VEHICLE_BOAT;
    game.vehicles[0].alive = 1;
    game.riding = 1;
    game.x = 447.0f;
    game.z = 440.5f;
    game.y = (float)(FLOOR_Y + 1) + PLAYER_EYE_HEIGHT;
    game.yaw = (float)(M_PI / 2.0);
    game.health = MAX_PLAYER_HEALTH;
    /* Streaming parado: a borda nunca fica pronta durante a espera. */
    world_request_window(game.world, 40, 40);
    drain(&game);
    world_request_window(game.world, 27, 27);
    CHECK(!world_chunk_is_ready(game.world, 28, 27));
    for (int f = 0; f < 120; ++f) {
        game_update(&game, INPUT_FORWARD, 0, DT);
        /* Sem streaming: registra a espera em vez de correr. */
        if (!game.vehicles[0].alive) {
            (void)fputs("boat: shatter na borda nao-pronta\n", stderr);
            game_free(&game);
            return 1;
        }
        if (game.health != MAX_PLAYER_HEALTH) {
            (void)fputs("boat: dano na espera\n", stderr);
            game_free(&game);
            return 1;
        }
        if (game.vehicles[0].x >= 448.0f &&
            !world_chunk_is_ready(game.world, 28, 27)) {
            (void)fputs("boat: entrou no chunk nao-pronto\n", stderr);
            game_free(&game);
            return 1;
        }
    }
    CHECK(game.vehicles[0].alive);
    drain(&game);
    for (int f = 0; f < 200; ++f) {
        game_update(&game, INPUT_FORWARD, 0, DT);
        if (game_load_progress(&game) == WORLD_STEP_ERROR) break;
        if (game.vehicles[0].x >= 448.0f) break;
    }
    CHECK(game.vehicles[0].alive);
    CHECK(game.vehicles[0].x >= 448.0f);
    CHECK(game.health == MAX_PLAYER_HEALTH);
    game_free(&game);
    return 0;
}

/* Carrinho contra a borda nao-pronta: segura sem descarrilar para o limbo. */
static int test_cart_hold(void) {
    Game game;
    new_game(&game);
    for (int x = 432; x <= 471; ++x) {
        (void)game_set_block(&game, x, FLOOR_Y, 440, BLOCK_STONE);
        (void)game_set_block(&game, x, FLOOR_Y + 1, 440, BLOCK_RAIL);
        (void)game_set_block(&game, x, FLOOR_Y + 2, 440, BLOCK_AIR);
        (void)game_set_block(&game, x, FLOOR_Y, 439, BLOCK_STONE);
        (void)game_set_block(&game, x, FLOOR_Y, 441, BLOCK_STONE);
    }
    drain(&game);
    game.vehicles[0].x = 445.5f;
    game.vehicles[0].y = (float)(FLOOR_Y + 1);
    game.vehicles[0].z = 440.5f;
    game.vehicles[0].vx = 5.0f;
    game.vehicles[0].vz = 0.0f;
    game.vehicles[0].kind = VEHICLE_CART;
    game.vehicles[0].alive = 1;
    game.riding = 1;
    game.x = 445.5f;
    game.z = 440.5f;
    game.y = (float)(FLOOR_Y + 1) + PLAYER_EYE_HEIGHT;
    game.yaw = (float)(M_PI / 2.0);
    game.health = MAX_PLAYER_HEALTH;
    world_request_window(game.world, 40, 40);
    drain(&game);
    world_request_window(game.world, 27, 27);
    CHECK(!world_chunk_is_ready(game.world, 28, 27));
    for (int f = 0; f < 120; ++f) {
        game_update(&game, INPUT_FORWARD, 0, DT);
        if (!game.vehicles[0].alive || game.health != MAX_PLAYER_HEALTH) {
            (void)fputs("cart: perda ou dano na espera\n", stderr);
            game_free(&game);
            return 1;
        }
        if (game.vehicles[0].x >= 448.0f &&
            !world_chunk_is_ready(game.world, 28, 27)) {
            (void)fputs("cart: entrou no chunk nao-pronto\n", stderr);
            game_free(&game);
            return 1;
        }
    }
    CHECK(game.vehicles[0].alive);
    drain(&game);
    for (int f = 0; f < 300; ++f) {
        game_update(&game, INPUT_FORWARD, 0, DT);
        if (game_load_progress(&game) == WORLD_STEP_ERROR) break;
        if (game.vehicles[0].x >= 448.0f) break;
    }
    CHECK(game.vehicles[0].alive);
    CHECK(game.vehicles[0].x >= 448.0f);
    game_free(&game);
    return 0;
}

/* Gerador que sempre falha: o erro e visivel e nunca vira ar. */
static int failing_generator(void *context, uint32_t seed, uint32_t version,
                             int chunk_x, int section_y, int chunk_z,
                             uint8_t *blocks, uint8_t *meta) {
    (void)context;
    (void)seed;
    (void)version;
    (void)chunk_x;
    (void)section_y;
    (void)chunk_z;
    (void)blocks;
    (void)meta;
    return 9;
}

static int test_generation_failure(void) {
    WorldConfig config;
    memset(&config, 0, sizeof(config));
    config.save_root = "unused";
    config.seed = SEED;
    config.generator_version = 1;
    config.generate_section = failing_generator;
    World *world = NULL;
    CHECK(world_create(&config, &world));
    world_request_window(world, 27, 27);
    int errored = 0;
    for (int i = 0; i < 2000; ++i) {
        if (world_stream_step(world) == WORLD_STEP_ERROR) {
            errored = 1;
            break;
        }
    }
    CHECK(errored);
    /* Falha nao publica nada: nem pronto, nem ar. */
    CHECK(!world_chunk_is_ready(world, 27, 27));
    {
        uint8_t v = 0;
        CHECK(world_get_block(world, 27 * 16, 17, 27 * 16, &v) ==
              WORLD_ACCESS_UNLOADED);
    }
    CHECK(world_clear_error(world));
    world_destroy(world);
    return 0;
}

int main(void) {
    int fails = 0;
    /* 1-4: eixos positivo/negativo; 5: diagonal no canto de 4 chunks. */
    fails += walk_case("+x", 447.5f, 440.5f, (float)(M_PI / 2.0),
                       INPUT_FORWARD, 28, 27);
    fails += walk_case("-x", 432.5f, 440.5f, (float)(-M_PI / 2.0),
                       INPUT_FORWARD, 26, 27);
    fails += walk_case("+z", 440.5f, 447.5f, 0.0f, INPUT_FORWARD, 27, 28);
    fails += walk_case("-z", 440.5f, 432.5f, (float)M_PI, INPUT_FORWARD,
                       27, 26);
    fails += walk_case("diag", 447.5f, 447.5f, (float)(M_PI / 4.0),
                       INPUT_FORWARD, 28, 28);
    /* 6: no chao (incluido nos casos acima via grounded); 7: caindo. */
    fails += test_falling_cross();
    /* 8: precipicio real. 9: destino nao-pronto (casos 1-5). */
    fails += test_precipice();
    fails += test_indefinite_hold();
    /* 10: falha de geracao. 11: retorno. 12: persistencia. */
    fails += test_generation_failure();
    fails += test_return_trip();
    fails += test_edit_persistence();
    /* Fronteiras exatas, negativas e borda do mapa. */
    fails += test_exact_border_ready();
    fails += test_negative_and_map_edge();
    /* Contrato estendido: sufocamento e veiculos. */
    fails += test_suffocation_unknown();
    fails += test_suffocation_real();
    fails += test_boat_hold();
    fails += test_cart_hold();
    if (fails) {
        (void)fprintf(stderr, "%d chunk-crossing check(s) failed\n", fails);
        return 1;
    }
    (void)puts("all chunk-crossing checks passed");
    return 0;
}
