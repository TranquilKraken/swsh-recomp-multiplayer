// SwSh Recomp start screen (from Let's Go Recomp 0.6.0's): a launcher's window (no system frame, taller than wide) with a sidebar - the project's
// icon, the pages, Play - and the page beside it: Game (the game files - picked once, set up and recompiled here:
// runtime/gamesetup.c - and the game options), Graphics (the window, then the F12 menu's graphics page:
// runtime/ui/settings_ui.mm), Image and sound (the same as the F12 menu's), Controls (keyboard / mouse),
// Multiplayer (runtime/ui/multiplayer_ui.mm) and Mods
// (the ones that come with the port: runtime/includedmods.c; and mods/: game files replaced, a translation for one;
// installed from a downloaded file: runtime/mods.c). The look is
// the F12 menu's. In English, or in Portuguese when the system's language is (LARECOMP_LANG=en|pt
// chooses; the shared pages speak Russian too). The choices go to larecomp.ini (settings.c; bind_key_* from
// runtime/hle/bindings.c).
// Tests: LARECOMP_LAUNCHER_SHOT=<frame> saves build/launcher.png (or LARECOMP_SHOT_PATH) and exits;
// LARECOMP_LAUNCHER_TAB=<n> opens that page (with LARECOMP_LAUNCHER_PRESS=<key names, '|' between them> it presses
// them, one every few frames); LARECOMP_LAUNCHER_AUTOPLAY=1 plays as soon as the game files are ready; LARECOMP_SETUP_DIR=<folder> sets them up
// from that folder at once; LARECOMP_MOD_INSTALL=<file or folder> installs a mod at once;
// LARECOMP_LAUNCHER_KEYS=1 opens the Controls page, =<slot> also waits for a new key for that input
// (runtime/input_bind.h BIND_*), and <slot>:<key name> presses that key for it.
#include <SDL3/SDL.h>
#include <float.h>
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>

#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_impl_vulkan.h"
#include "imgui_impl_sdl3.h"
#include "multiplayer_ui.h"
#include "osk.h"
#include "settings_ui.h"

extern "C" {
#include "gamesetup.h"
#include "includedmods.h"
#include "input_bind.h"
#include "mods.h"
#include "paths.h"
#include "settings.h"
void settings_save(void);
void ui_window_init(void);
SDL_Window *ui_window(void);
void menu_apply_window_requests(void *sdl_window);
bool vk_frame_begin(const float clear[4]);
void vk_frame_end(const char *shot_path);
void *vk_frame_cmd(void);
bool vk_imgui_backend_init(void);
bool shader_prep_start_image(const char *romfs_bin);  // runtime/nvn/vulkan/prep.c
int shader_prep_state(void);
int shader_prep_progress(float *frac);
float shader_prep_eta(void);
void vk_imgui_backend_shutdown(void);
bool swsh60_supported(const char *exefs);  // runtime/hle/swsh60.c
}

// ------------------------------------------------------------------ language
// (runtime/ui/settings_ui.h picks it; this screen's own strings are English or Portuguese)
static bool g_pt;
#define T(en, pt) (g_pt ? (pt) : (en))
static float g_scale = 1;  // the window's height over 1080 (ui_scale): fixed sizes below are for 1080 px

// ------------------------------------------------------------------ keyboard
// The game's actions with the key bound to each. Click one, then press the new key (Esc or 5 s cancels; a key already
// in use swaps over). Controllers keep their buttons: nothing to set for them.
static const struct { int slot; const char *en, *pt; } k_actions[] = {
    {BIND_LS_UP, "Walk up", "Andar para cima"},             {BIND_A, "A (or Enter): confirm", "A (ou Enter): confirmar"},
    {BIND_LS_DOWN, "Walk down", "Andar para baixo"},         {BIND_B, "B (or Backspace): back", "B (ou Backspace): cancelar"},
    {BIND_LS_LEFT, "Walk left", "Andar para a esquerda"},    {BIND_X, "X: menu", "X: menu"},
    {BIND_LS_RIGHT, "Walk right", "Andar para a direita"},   {BIND_Y, "Y: Y-Comm", "Y: Y-Comm"},
    {BIND_UP, "D-pad up", "Direcional cima"},                {BIND_L, "L: camera / page", "L: câmera / página"},
    {BIND_DOWN, "D-pad down", "Direcional baixo"},           {BIND_R, "R: Rotom bike / page", "R: bicicleta / página"},
    {BIND_LEFT, "D-pad left", "Direcional esquerda"},        {BIND_PLUS, "+: bike", "+: bicicleta"},
    {BIND_RIGHT, "D-pad right", "Direcional direita"},       {BIND_MINUS, "-: menu", "-: menu"},
};

static const char *key_name(int sc) {
    switch (sc) {
    case SDL_SCANCODE_SPACE: return T("Space", "Espaço");
    case SDL_SCANCODE_RETURN: return "Enter";
    case SDL_SCANCODE_UP: return T("Up arrow", "Seta cima");
    case SDL_SCANCODE_DOWN: return T("Down arrow", "Seta baixo");
    case SDL_SCANCODE_LEFT: return T("Left arrow", "Seta esquerda");
    case SDL_SCANCODE_RIGHT: return T("Right arrow", "Seta direita");
    case 0: return T("(none)", "(nenhuma)");
    default: return bind_key_label(sc);
    }
}

static void keys_section(void) {
    int cap_dev, cap_slot, ms_left;
    bind_capture_active(&cap_dev, &cap_slot, &ms_left);
    const size_t n = sizeof k_actions / sizeof k_actions[0];
    const char *sl[] = {T("Mouse sensitivity", "Sensibilidade do mouse"), T("Controller stick dead zone", "Zona morta do analógico"),
                        T("Camera with the mouse", "Câmera com o mouse")};
    const char *labels[sizeof k_actions / sizeof k_actions[0] + 3];  // (one values' column for the keys and the sliders)
    for (size_t i = 0; i < n; i++) labels[i] = T(k_actions[i].en, k_actions[i].pt);
    labels[n] = sl[0], labels[n + 1] = sl[1], labels[n + 2] = sl[2];
    float x = ui_label_x(labels, (int)n + 3);
    ui_heading(T("Keyboard", "Teclado"));
    for (size_t k = 0; k < n; k++) {
        size_t i = k < n / 2 ? k * 2 : (k - n / 2) * 2 + 1;  // (in pairs in the table: the moves, then the buttons)
        int slot = k_actions[i].slot;
        bool waiting = cap_dev == BIND_DEV_KEY && cap_slot == slot;
        char txt[96];
        if (waiting) snprintf(txt, sizeof txt, "%s %d", T("Press a key...", "Aperte a tecla..."), (ms_left + 999) / 1000);
        else snprintf(txt, sizeof txt, "%s", key_name(g_bind_key[slot]));
        // (waiting: green; a key changed from the default: gold)
        ImU32 col = waiting ? ImGui::GetColorU32(UI_GREEN_TEXT) : !bind_is_default_slot(BIND_DEV_KEY, slot) ? ImGui::GetColorU32(UI_GOLD) : 0;
        ui_row(labels[i], x);
        ImGui::PushID(slot);
        if (ui_value_button("##key", txt, col)) {
            if (waiting) bind_capture_cancel();
            else bind_capture_begin(BIND_DEV_KEY, slot);
        }
        ImGui::PopID();
    }
    ImGui::PushTextWrapPos(0);
    if (cap_dev == BIND_DEV_KEY)
        ImGui::TextDisabled("%s", T("Press the new key. Esc cancels; a key already in use swaps over.",
                                    "Aperte a nova tecla. Esc cancela; uma tecla já usada troca de lugar."));
    ImGui::PopTextWrapPos();
    if (!bind_is_default(BIND_DEV_KEY)) {
        ui_group_gap();
        if (ui_button(T("Restore default keys", "Restaurar teclas padrão"))) bind_reset(BIND_DEV_KEY);
    }
    ui_heading(T("Mouse and controller", "Mouse e controle"));
    ImGui::PushTextWrapPos(0);
    ImGui::TextDisabled("%s", T("The right stick moves the camera (numpad 8 / 4 / 5 / 6 on the keyboard). The mouse: drag "
                                "with the right button to turn the camera (a quick right click is B), left click A, middle "
                                "button X (menu), wheel up / down in menus and lists, side buttons L / R.",
                                "O analógico direito move a câmera (8 / 4 / 5 / 6 do teclado numérico). O mouse: arraste com o "
                                "botão direito para girar a câmera (um clique rápido no direito é B), clique esquerdo A, botão "
                                "do meio X (menu), roda sobe / desce nos menus e listas, botões laterais L / R."));
    ImGui::PopTextWrapPos();
    {
        const char *mc[] = {T("Off", "Desligada"), T("Holding the right button", "Segurando o botão direito"),
                            T("Always (the window holds the mouse)", "Sempre (o mouse fica preso na janela)")};
        int v = g_settings.mouse_cam < 0 || g_settings.mouse_cam > 2 ? 2 : g_settings.mouse_cam;
        ui_row(sl[2], x);
        if (ui_combo("##mousecam", &v, mc, 3)) g_settings.mouse_cam = v;
        ui_tip(T("Always: click into the game to hold the mouse; F12, Esc or Alt+Tab let it go.",
                 "Sempre: clique no jogo para prender o mouse; F12, Esc ou Alt+Tab soltam."));
    }
    ui_row(sl[0], x);
    ui_slider("##mouse", &g_settings.mouse_sens, 0.02f, 0.30f, "%.2f", 0.01f);
    ui_row(sl[1], x);
    ui_slider("##dead", &g_settings.stick_deadzone, 0.0f, 0.40f, "%.2f", 0.01f);
}

// ------------------------------------------------------------------ file dialogs (SDL calls back on any thread)
static pthread_mutex_t g_pick_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_pick_game[1024], g_pick_mod[1024];
static std::atomic<bool> g_no_dialog;  // the system couldn't show one (a Steam Deck in Game Mode)
static bool picked(const char *const *files) {
    g_no_dialog = !files;
    if (!files) SDL_Log("[launcher] file dialog: %s", SDL_GetError());
    return files && files[0];
}
static void no_dialog_note(void) {
    if (!g_no_dialog) return;
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(UI_RED_TEXT, "%s", T("This system couldn't open a file window. On a Steam Deck, do this in Desktop Mode or in Recomp Launcher.",
                                            "O sistema não abriu a janela de arquivos. No Steam Deck, faça isso no modo Desktop ou no Recomp Launcher."));
    ImGui::PopTextWrapPos();
}
static void SDLCALL picked_game(void *, const char *const *files, int) {
    if (!picked(files)) return;
    pthread_mutex_lock(&g_pick_lock);
    snprintf(g_pick_game, sizeof g_pick_game, "%s", files[0]);
    pthread_mutex_unlock(&g_pick_lock);
}
static void SDLCALL picked_mod(void *, const char *const *files, int) {
    if (!picked(files)) return;
    pthread_mutex_lock(&g_pick_lock);
    snprintf(g_pick_mod, sizeof g_pick_mod, "%s", files[0]);
    pthread_mutex_unlock(&g_pick_lock);
}
static bool take(char *slot, char *out, size_t n) {
    pthread_mutex_lock(&g_pick_lock);
    bool got = slot[0] != 0;
    if (got) snprintf(out, n, "%s", slot), slot[0] = 0;
    pthread_mutex_unlock(&g_pick_lock);
    return got;
}

// ------------------------------------------------------------------ the game files section
static const ImVec4 &k_green = UI_GREEN_TEXT, &k_red = UI_RED_TEXT;

static void game_files_section(SDL_Window *win) {
    ui_heading(T("Game files", "Arquivos do jogo"));
    int st = setup_state();
    if (setup_running()) {
        static const char *const en[] = {"", "Looking for the game files...", "Copying the game files...",
                                         "Building the game data image...", "Reading the game code...",
                                         "Recompiling the game code...", "Finishing..."};
        static const char *const pt[] = {"", "Procurando os arquivos do jogo...", "Copiando os arquivos do jogo...",
                                         "Montando a imagem de dados do jogo...", "Lendo o código do jogo...",
                                         "Recompilando o código do jogo...", "Finalizando..."};
        ImGui::TextUnformatted(st >= 1 && st <= 6 ? T(en[st], pt[st]) : "...");
        ImGui::ProgressBar(setup_progress(), ImVec2(-FLT_MIN, 0));
        ImGui::TextDisabled("%s", T("This takes a while (about 40 minutes), only once. The game can be played when it's done.",
                                    "Isso demora (uns 40 minutos), só uma vez. O jogo fica liberado quando terminar."));
        return;
    }
    bool ready = setup_ready();
    if (ready) {
        const char *title = game_title("extracted/exefs");
        ImGui::TextColored(k_green, g_pt ? "%s - pronto para jogar" : "%s - ready to play", title ? title : "Pokémon");
        if (ui_button(T("Change folder...", "Trocar pasta..."))) SDL_ShowOpenFolderDialog(picked_game, NULL, win, NULL, false);
        no_dialog_note();
        return;
    }
    if (st >= SETUP_FAIL_NOT_FOUND) {
        static const char *const en[] = {"No game files found in that folder.", "Those are packed game files (.xci / .nsp).",
                                         "That's not Pokémon Sword or Shield.", "The files couldn't be copied.",
                                         "The game code didn't build.", "The game code builder is missing from this copy.",
                                         "The game data image is incomplete or unreadable."};
        static const char *const pt[] = {"Nenhum arquivo do jogo nessa pasta.", "Esses são arquivos do jogo empacotados (.xci / .nsp).",
                                         "Isso não é o Pokémon Sword nem o Shield.", "Os arquivos não puderam ser copiados.",
                                         "O código do jogo não compilou.", "O compilador do código do jogo não está nesta cópia.",
                                         "A imagem de dados do jogo está incompleta ou ilegível."};
        static const char *const en_h[] = {"Choose the folder that holds exefs and romfs.", "Extract them first (exefs and romfs).",
                                           "Pick the folder of your own extracted Sword or Shield (with the 1.3.2 update).", "Check there are about 15 GB free and try again.",
                                           "Check there are about 2 GB free and try again; details in lasrecomp.log.", "Download the release again.",
                                           "Pick the folder of the whole game (the base game with the 1.3.2 update), not a mod's or the update's alone."};
        static const char *const pt_h[] = {"Escolha a pasta que tem exefs e romfs.", "Extraia antes (exefs e romfs).",
                                           "Escolha a pasta do seu Sword ou Shield extraído (com a atualização 1.3.2).", "Confira se há uns 15 GB livres e tente de novo.",
                                           "Confira se há uns 2 GB livres e tente de novo; detalhes no lasrecomp.log.", "Baixe a release de novo.",
                                           "Escolha a pasta do jogo inteiro (a base com a atualização 1.3.2), não a de um mod nem só a da atualização."};
        int k = st - SETUP_FAIL_NOT_FOUND;
        ImGui::TextColored(k_red, "%s", T(en[k], pt[k]));
        ImGui::TextDisabled("%s", T(en_h[k], pt_h[k]));
    } else {
        ImGui::PushTextWrapPos(0);
        ImGui::TextUnformatted(T("Select the folder with your own extracted Pokémon Sword or Shield, 1.3.2 (exefs and romfs).",
                                 "Selecione a pasta com o seu Pokémon Sword ou Shield 1.3.2 extraído (exefs e romfs)."));
        ImGui::PopTextWrapPos();
    }
    if (ui_button(T("Select game folder...", "Selecionar pasta do jogo..."), -1))
        SDL_ShowOpenFolderDialog(picked_game, NULL, win, NULL, false);
    no_dialog_note();
}

// ------------------------------------------------------------------ the Mods tab
// The folders under mods/ that hold a romfs/ (runtime/mods.h): one active at a time, or none (the game as it is)
static const char *lang_name(const char *code) {
    static const struct { const char *code, *en, *pt; } k[] = {
        {"en-US", "English", "inglês"}, {"es", "Spanish", "espanhol"}, {"fr", "French", "francês"}, {"de", "German", "alemão"},
        {"it", "Italian", "italiano"}, {"ja", "Japanese", "japonês"}, {"ko", "Korean", "coreano"},
        {"zh-CN", "Simplified Chinese", "chinês simplificado"}, {"zh-TW", "Traditional Chinese", "chinês tradicional"}};
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++) if (!strcmp(k[i].code, code)) return T(k[i].en, k[i].pt);
    return code;
}

// The mods in their order (the active ones first, as larecomp.ini lists them: "<name>|<name>..."), and which are on
static char g_mods[MODS_MAX][128];
static bool g_mod_on[MODS_MAX];
static int g_nmods;
// Reads mods/ again: the names in `active` ('|' between them) on and first, in that order; the rest after, off
static void mods_reload(const char *active) {
    char found[MODS_MAX][128];
    int n = mods_list(found, MODS_MAX);
    bool used[MODS_MAX] = {};
    g_nmods = 0;
    char list[sizeof g_settings.mod];
    snprintf(list, sizeof list, "%s", active);
    for (char *save = NULL, *name = strtok_r(list, "|", &save); name; name = strtok_r(NULL, "|", &save))
        for (int i = 0; i < n; i++)
            if (!used[i] && !strcmp(found[i], name)) {
                used[i] = true;
                snprintf(g_mods[g_nmods], sizeof g_mods[0], "%s", found[i]);
                g_mod_on[g_nmods++] = true;
            }
    for (int i = 0; i < n; i++)
        if (!used[i]) snprintf(g_mods[g_nmods], sizeof g_mods[0], "%s", found[i]), g_mod_on[g_nmods++] = false;
}
// The active ones, in order, as larecomp.ini keeps them
static void mods_active(char *out, size_t cap) {
    out[0] = 0;
    for (int i = 0; i < g_nmods; i++)
        if (g_mod_on[i]) {
            if (out[0]) strncat(out, "|", cap - strlen(out) - 1);
            strncat(out, g_mods[i], cap - strlen(out) - 1);
        }
}

// Something on the page changed: into larecomp.ini at once, so it is still there if the player closes the launcher
static void save_mods(void) {
    mods_active(g_settings.mod, sizeof g_settings.mod);
    settings_save();
}

// An on / off switch at x, as tall as a row: green with the knob at the right when on. True when it is pressed.
static bool mod_switch(const char *id, float x, bool on) {
    float h = ImGui::GetFrameHeight(), w = h * 1.45f, y = ImGui::GetCursorScreenPos().y;
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    bool pressed = ImGui::InvisibleButton(id, ImVec2(w, h), ImGuiButtonFlags_EnableNav);  // (the keyboard reaches it)
    float track = h * 0.62f, cy = y + h * 0.5f, knob = track * 0.5f - 3 * g_scale;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(x, cy - track * 0.5f), ImVec2(x + w, cy + track * 0.5f),
                      on ? ImGui::GetColorU32(ImGuiCol_PlotHistogram) : ImGui::GetColorU32(IM_COL32(126, 136, 110, 255)), track * 0.5f);
    dl->AddCircleFilled(ImVec2(on ? x + w - track * 0.5f : x + track * 0.5f, cy), knob, ImGui::GetColorU32(IM_COL32_WHITE));
    return pressed;
}

// The mods that come with the port (runtime/includedmods.h): a switch each, what it does under it, and why it can't be
// used when it can't. making: they are being made, so the choice has to stay as it is for a moment.
static void included_section(bool making) {
    const struct { const char *name, *what; } mods[INCLUDED_MODS] = {
        {T("Gym outfits", "Roupas de Ginásio"),
         T("Choose what you wear in Gym challenges, at the changing room door in Gym lobbies.",
           "Escolha o que vestir nos desafios de Ginásio, na porta do vestiário na entrada dos Ginásios.")},
        {T("Black menus", "Menus pretos"),
         T("Black menus and battle panels, and grey message boxes. Hides the Y-Comm button and stamps while you walk around; Y-Comm still works.",
           "Menus e painéis de batalha pretos, e caixas de mensagem cinza. Esconde o botão e os selos do Y-Comm enquanto você anda; o Y-Comm continua funcionando.")},
        {T("Black menus, X and Y swapped", "Menus pretos, X e Y trocados"),
         T("The same, including the hidden Y-Comm button, and button pictures show X as Y and Y as X. For an Xbox controller with the Western layout (Game page).",
           "O mesmo, inclusive o botão do Y-Comm escondido, e os ícones dos botões mostram X como Y e Y como X. Para um controle de Xbox com o layout Ocidental (página Jogo).")},
    };
    ui_heading(T("Included", "Incluídos"));
    for (int i = 0; i < INCLUDED_MODS; i++) {
        ImGui::PushID(i);
        IncludedState state = included_mod_state(i);
        bool usable = state == INCLUDED_USABLE;
        ImGui::BeginDisabled(!usable || making);
        ui_pill_row();
        float h = ImGui::GetFrameHeight();
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddText(ImVec2(p.x, p.y + (h - ImGui::GetTextLineHeight()) * 0.5f),
                                            ImGui::GetColorU32(ImGuiCol_Text), mods[i].name);
        bool on = usable && included_mod_on(i);
        if (mod_switch("##included", ImGui::GetCurrentWindow()->WorkRect.Max.x - ui_inset() * 0.6f - h * 1.45f, on)) {
            included_mod_switch(i, !on);
            save_mods();
        }
        if (i != INCLUDED_GYM_OUTFITS) ui_tip(T("Only one of the two black menus can be on.", "Só um dos dois menus pretos pode ficar ligado."));
        ImGui::EndDisabled();
        ImGui::PushTextWrapPos(0);
        ImGui::TextDisabled("%s", mods[i].what);
        if (state == INCLUDED_NEEDS_SWORD_132)
            ImGui::TextUnformatted(T("Works only with Pokémon Sword 1.3.2.", "Funciona só com Pokémon Sword 1.3.2."));
        if (state == INCLUDED_HAS_RIVAL)
            ImGui::Text(g_pt ? "Para usar, desligue \"%s\" abaixo: ele muda as mesmas telas." : "To use it, turn off \"%s\" below: it changes the same screens.",
                        included_mod_rival(i));
        if (included_mods_making() == INCLUDED_FAILED && included_mods_failed() == i && on)
            ImGui::TextColored(k_red, "%s", T("Couldn't be made from your game files. Turn it off to play without it. The reason is in lasrecomp.log.",
                                              "Não foi possível criá-lo a partir dos seus arquivos do jogo. Desligue para jogar sem ele. O motivo está em lasrecomp.log."));
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, 4 * g_scale));  // (its text is nearer to its own switch than to the next one)
        ImGui::PopID();
    }
}

static void mods_section(SDL_Window *win, int inst) {
    static const SDL_DialogFileFilter filters[] = {{"Mod (.zip, .rar, .7z)", "zip;rar;7z"}};
    ui_heading(T("Your mods", "Seus mods"));
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(T("Mods that replace the game's files (a romfs folder, as Atmosphere's LayeredFS): translations, textures, models. "
                             "Mods of the game's code (exefs, IPS patches, cheats) don't work in this port.",
                             "Mods que trocam arquivos do jogo (uma pasta romfs, como o LayeredFS do Atmosphere): traduções, texturas, modelos. "
                             "Mods do código do jogo (exefs, patches IPS, cheats) não funcionam neste port."));
    ImGui::TextDisabled("%s", T("Turn on the ones to use (several at once). Where two change the same file, the higher one wins: the arrows move it. "
                                "Yours win over the included ones.",
                                "Ligue os que vão ser usados (vários ao mesmo tempo). Se dois trocam o mesmo arquivo, vale o de cima: as setas mudam a ordem. "
                                "Os seus valem mais que os incluídos."));
    ImGui::PopTextWrapPos();
    // each mod a row: its name (cut short with "..." when long: the whole of it in the tip), an on / off switch and the
    // arrows that move it up / down at the row's right end (bare on the pill; a circle under the mouse)
    int move = -1, dir = 0;
    ImGui::PushStyleColor(ImGuiCol_Button, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
    for (int i = 0; i < g_nmods; i++) {
        ImGui::PushID(i);
        ui_pill_row();
        ImGuiWindow *w = ImGui::GetCurrentWindow();
        ImDrawList *dl = w->DrawList;
        float h = ImGui::GetFrameHeight(), sp = ImGui::GetStyle().ItemSpacing.x, gap = sp * 0.5f, sw = h * 1.45f;
        ImVec2 p = ImGui::GetCursorScreenPos();
        float end = w->WorkRect.Max.x - ui_inset() * 0.6f, ax = end - h * 2 - gap, sx = ax - sp - sw, nmax = sx - sp * 1.5f;
        ImVec2 ts = ImGui::CalcTextSize(g_mods[i]);
        float ty = p.y + (h - ts.y) * 0.5f;
        ImGui::RenderTextEllipsis(dl, ImVec2(p.x, ty), ImVec2(nmax, ty + ts.y), nmax, nmax, g_mods[i], NULL, &ts);
        if (mod_switch("##on", sx, g_mod_on[i])) g_mod_on[i] = !g_mod_on[i], save_mods();
        const char *lang = mod_language(g_mods[i]);
        char tip[320];
        if (lang) snprintf(tip, sizeof tip, g_pt ? "%s: troca os textos em %s." : "%s: replaces the %s texts.", g_mods[i], lang_name(lang));
        else snprintf(tip, sizeof tip, "%s", g_mods[i]);
        ui_tip(tip);
        ImGui::SetCursorScreenPos(ImVec2(ax, p.y));
        ImGui::BeginDisabled(i == 0);
        if (ImGui::ArrowButton("##up", ImGuiDir_Up)) move = i, dir = -1;
        ImGui::EndDisabled();
        ImGui::SameLine(0, gap);
        ImGui::BeginDisabled(i == g_nmods - 1);
        if (ImGui::ArrowButton("##down", ImGuiDir_Down)) move = i, dir = 1;
        ImGui::EndDisabled();
        ImGui::PopID();
    }
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    if (move >= 0) {  // (swapped with the one above / below it)
        int j = move + dir;
        char name[128];
        bool on = g_mod_on[move];
        memcpy(name, g_mods[move], sizeof name), memcpy(g_mods[move], g_mods[j], sizeof name), memcpy(g_mods[j], name, sizeof name);
        g_mod_on[move] = g_mod_on[j], g_mod_on[j] = on;
        save_mods();
    }
    if (!g_nmods) ImGui::TextDisabled("%s", T("No mods in the mods folder yet.", "Nenhum mod na pasta mods ainda."));
    ui_group_gap();
    if (inst == MOD_INSTALL_RUNNING) ImGui::TextDisabled("%s", T("Installing the mod...", "Instalando o mod..."));
    else if (ui_button(T("Install a mod...", "Instalar mod..."))) SDL_ShowOpenFileDialog(picked_mod, NULL, win, filters, 1, NULL, false);
    ImGui::SameLine();
    if (ui_button(T("Open the mods folder", "Abrir a pasta de mods"))) {
        char url[1200];
        const char *dir = mods_dir_abs();
        snprintf(url, sizeof url, "file://%s%s", dir[0] == '/' ? "" : "/", dir);
        for (char *c = url; *c; c++) if (*c == '\\') *c = '/';
        SDL_OpenURL(url);
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", T("A mod copied there by hand (its folder, with a romfs inside) shows up here when you come back.",
                                  "Um mod copiado para lá à mão (a pasta dele, com uma romfs dentro) aparece aqui quando você voltar."));
    no_dialog_note();
    if (inst == MOD_INSTALL_FAIL_UNPACK || inst == MOD_INSTALL_FAIL_NOT_MOD)
        ImGui::TextColored(k_red, "%s", inst == MOD_INSTALL_FAIL_UNPACK ? T("Couldn't unpack that file.", "Não foi possível abrir esse arquivo.")
                                                                        : T("No mod for this game in that file (no romfs folder).",
                                                                            "Esse arquivo não tem mod para este jogo (nenhuma pasta romfs)."));
}

// ------------------------------------------------------------------ the launcher's window
// A launcher's own window while the start screen is up: no system frame (dragged by its top strip; its own minimize and
// close buttons), taller than wide, in the middle of the screen. Play gives the game its window back: the frame, the
// size it had (1280 x 720, or LARECOMP_WINDOW) and full screen when that setting is on.
static float g_drag_h, g_buttons_w;  // (logical pixels: the strip that drags the window, the buttons at its right end)
static SDL_HitTestResult SDLCALL launcher_hit(SDL_Window *win, const SDL_Point *pt, void *) {
    int w = 0, h = 0;
    SDL_GetWindowSize(win, &w, &h);
    return pt->y < g_drag_h && pt->x < w - g_buttons_w ? SDL_HITTEST_DRAGGABLE : SDL_HITTEST_NORMAL;
}
static int g_game_w = 1280, g_game_h = 720;
static void window_as_launcher(SDL_Window *win) {
    int w, h;
    SDL_GetWindowSize(win, &w, &h);
    if (!(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) && w > 0 && h > 0 && !getenv("LARECOMP_LAUNCHER_SHOT")) g_game_w = w, g_game_h = h;
    if (getenv("LARECOMP_WINDOW")) sscanf(getenv("LARECOMP_WINDOW"), "%dx%d", &g_game_w, &g_game_h);
    SDL_SetWindowFullscreen(win, false);
    SDL_Rect usable = {0, 0, 1920, 1040};
    SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(win), &usable);
    int lh = usable.h * 86 / 100 < 900 ? usable.h * 86 / 100 : 900, lw = lh * 86 / 100;
    SDL_SetWindowBordered(win, false);
    SDL_SetWindowResizable(win, false);
    SDL_SetWindowSize(win, lw, lh);
    SDL_SetWindowPosition(win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_SetWindowHitTest(win, launcher_hit, NULL);
}
static void window_as_game(SDL_Window *win) {
    SDL_SetWindowHitTest(win, NULL, NULL);
    SDL_SetWindowBordered(win, true);
    SDL_SetWindowResizable(win, true);
    SDL_SetWindowSize(win, g_game_w, g_game_h);
    SDL_SetWindowPosition(win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    if (settings_start_fullscreen() && !getenv("LARECOMP_WINDOW") && !getenv("LARECOMP_HIDDEN")) SDL_SetWindowFullscreen(win, true);
    // black at the new size until the game draws (else the launcher's last image stayed in a corner while it loads);
    // vk_frame_begin makes the swapchain again for the new size
    SDL_SyncWindow(win);
    SDL_PumpEvents();
    static const float black[4] = {0, 0, 0, 1};
    for (int i = 0; i < 3; i++)
        if (vk_frame_begin(black)) vk_frame_end(NULL);
}

// The project's icon (the Master Ball: icon.png beside the exe, or docs/icon), for the sidebar
extern "C" uint64_t vk_imgui_texture_rgba(const void *rgba, int w, int h);  // runtime/nvn/vulkan/imgui_glue.cpp
static ImTextureID icon_texture(void) {
    char p[1100];
    if (!rt_resource("icon.png", "docs/icon/icon_1024.png", p, sizeof p)) return 0;
    SDL_Surface *s = SDL_LoadPNG(p);
    if (!s) return 0;
    for (int size = s->w / 2; size >= 256; size /= 2) {  // (halved in steps: smooth at the size it is drawn)
        SDL_Surface *t = SDL_ScaleSurface(s, size, size, SDL_SCALEMODE_LINEAR);
        if (!t) break;
        SDL_DestroySurface(s);
        s = t;
    }
    SDL_Surface *rgba = SDL_ConvertSurface(s, SDL_PIXELFORMAT_ABGR8888);  // (R, G, B, A bytes in memory)
    SDL_DestroySurface(s);
    if (!rgba) return 0;
    ImTextureID id = (ImTextureID)vk_imgui_texture_rgba(rgba->pixels, rgba->w, rgba->h);
    SDL_DestroySurface(rgba);
    return id;
}

// A window button in the top right corner (minimize: a line, close: an X), drawn so no font is needed
static bool window_button(const char *id, bool close, float size) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool hit = ImGui::InvisibleButton(id, ImVec2(size, size));
    ImDrawList *dl = ImGui::GetWindowDrawList();
    if (ImGui::IsItemHovered())
        dl->AddRectFilled(p, ImVec2(p.x + size, p.y + size), close ? IM_COL32(196, 43, 28, 255) : IM_COL32(255, 255, 255, 150), size * 0.2f);
    ImU32 col = close && ImGui::IsItemHovered() ? IM_COL32(255, 255, 255, 255) : IM_COL32(60, 62, 56, 255);
    float m = size * 0.34f, t = size * 0.06f > 1 ? size * 0.06f : 1;
    if (close) {
        dl->AddLine(ImVec2(p.x + m, p.y + m), ImVec2(p.x + size - m, p.y + size - m), col, t);
        dl->AddLine(ImVec2(p.x + size - m, p.y + m), ImVec2(p.x + m, p.y + size - m), col, t);
    } else {
        dl->AddLine(ImVec2(p.x + m, p.y + size * 0.5f), ImVec2(p.x + size - m, p.y + size * 0.5f), col, t);
    }
    return hit;
}

// ------------------------------------------------------------------ the start screen
extern "C" void launcher_lg_run(const char *root) {
    ui_pick_language();
    g_pt = g_ui_lang == 1;
    ui_window_init();
    SDL_Window *win = ui_window();
    window_as_launcher(win);
    ImGuiContext *prev_ctx = ImGui::GetCurrentContext();  // (the in-game menu's, when back here after a reboot)
    ImGuiContext *ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.IniFilename = NULL;
    UiFonts fonts = ui_load_fonts();
    ui_style();
    UiScaler scaler;
    ImGui_ImplSDL3_InitForVulkan(win);
    vk_imgui_backend_init();
    ImTextureID icon = icon_texture();

    static const char *const res_en[] = {"Automatic", "720p", "1080p", "1440p", "4K"};
    static const char *const res_pt[] = {"Automática", "720p", "1080p", "1440p", "4K"};
    static const int res_lines[] = {0, 720, 1080, 1440, 2160};
    int res = 0;
    for (int i = 0; i < 5; i++) if (res_lines[i] == g_settings.res_height) res = i;
    bool full = g_settings.fullscreen, wildb = g_settings.wild_battle, skipc = g_settings.skip_controller;
    mods_reload(g_settings.mod);  // (the folders under mods/: runtime/mods.h)
    long shot_at = getenv("LARECOMP_LAUNCHER_SHOT") ? atol(getenv("LARECOMP_LAUNCHER_SHOT")) : 0, frame = 0;
    bool autoplay = getenv("LARECOMP_LAUNCHER_AUTOPLAY") != NULL;
    bool play = false;       // the game starts
    bool pressed = false;    // Play was pressed: the included mods that are on are made first
    bool making = false;     // they are being made
    const char *press_test = getenv("LARECOMP_LAUNCHER_PRESS");
    const char *keys_test = getenv("LARECOMP_LAUNCHER_KEYS");
    enum { TAB_GAME, TAB_GRAPHICS, TAB_IMAGE, TAB_CONTROLS, TAB_MULTIPLAYER, TAB_MODS, NTABS };
    int tab = getenv("LARECOMP_LAUNCHER_TAB") ? atoi(getenv("LARECOMP_LAUNCHER_TAB")) : keys_test ? TAB_CONTROLS : TAB_GAME;
    if (keys_test && atoi(keys_test) > 0) bind_capture_begin(BIND_DEV_KEY, atoi(keys_test));
    if (getenv("LARECOMP_SETUP_DIR")) setup_start(getenv("LARECOMP_SETUP_DIR"));
    if (getenv("LARECOMP_MOD_INSTALL")) mod_install_start(getenv("LARECOMP_MOD_INSTALL"));
    static const float bg[4] = {0.70f, 0.84f, 0.99f, 1};  // (the F12 menu's look: ui_backdrop over it)
    // (Play in Sword's blue; the names stay Let's Go's)
    const ImVec4 side_bg(1, 1, 1, 0.55f), gold(0.07f, 0.42f, 0.88f, 1), gold_hover(0.16f, 0.52f, 0.97f, 1),
        gold_text(1, 1, 1, 1);

    int shown_tab = tab;  // (the page drawn last)
    while (!play) {
        menu_apply_window_requests(win);
        SDL_Event e;
        bool focus_back = false;
        while (SDL_PollEvent(&e)) {
            if (bind_capture_event(&e)) continue;  // (waiting for a new key: the press is the binding's)
            ImGui_ImplSDL3_ProcessEvent(&e);
            if (e.type == SDL_EVENT_QUIT) exit(0);
            if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED) focus_back = true;
        }
        char path[1024];
        if (take(g_pick_game, path, sizeof path)) setup_start(path);
        {   // a new version over set-up game files: its game code is rebuilt by itself (once: a failure shows and waits).
            // From Let's Go Recomp (db1b439): the library id follows the generator, so an update asked for the folder again.
            static bool rebuilt;
            if (!rebuilt && !setup_running() && setup_needs_build()) {
                rebuilt = true;
                setup_start(NULL);
            }
        }
        if (take(g_pick_mod, path, sizeof path)) mod_install_start(path);
        static int last_install;
        int inst = mod_install_state();
        if ((inst != last_install && inst == MOD_INSTALL_DONE) || focus_back) {  // a new mod (installed, or copied by hand)
            char was[sizeof g_settings.mod], want[sizeof g_settings.mod + 130];
            mods_active(was, sizeof was);
            bool installed = inst != last_install && inst == MOD_INSTALL_DONE;
            if (installed) snprintf(want, sizeof want, "%s%s%s", mod_install_name(), was[0] ? "|" : "", was);
            else snprintf(want, sizeof want, "%s", was);  // (a new one installed: on, and first)
            mods_reload(want);
            mods_changed();
            if (installed) save_mods();
        }
        last_install = inst;
        bool ready = !setup_running() && setup_ready();
        if (ready && !shader_prep_state()) {  // (shaders prepared here, while the options are looked at: nvn/vulkan/prep.c)
            char img[1100];
            snprintf(img, sizeof img, "%s/romfs.bin", root && *root ? root : "extracted");
            shader_prep_start_image(img);
        }
        if (autoplay && ready && inst != MOD_INSTALL_RUNNING) pressed = true, autoplay = false;
        if (pressed && !making) included_mods_make_start(), making = true;  // (a moment; nothing to make: at once)
        pressed = false;
        if (making && included_mods_making() == INCLUDED_MADE) making = false, play = true, mods_changed();
        if (making && included_mods_making() == INCLUDED_FAILED) making = false, tab = TAB_MODS;  // (the page says which)
        if (!vk_frame_begin(bg)) { SDL_Delay(16); continue; }
        if (keys_test && strchr(keys_test, ':') && frame == 5) {  // "<slot>:<key name>": the key pressed for the test
            SDL_Event k = {};
            k.type = SDL_EVENT_KEY_DOWN;
            k.key.scancode = SDL_GetScancodeFromName(strchr(keys_test, ':') + 1);
            k.key.down = true;
            SDL_PushEvent(&k);
        }
        if (press_test && *press_test && frame >= 20 && frame % 10 == 0) {  // the next key of the test
            char key[32];
            snprintf(key, sizeof key, "%.*s", (int)strcspn(press_test, "|"), press_test);
            press_test += strlen(key) + (press_test[strlen(key)] == '|');
            for (int down = 1; down >= 0; down--) {
                SDL_Event k = {};
                k.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
                k.key.windowID = SDL_GetWindowID(win);
                k.key.key = SDL_GetKeyFromName(key);
                k.key.scancode = SDL_GetScancodeFromName(key);
                k.key.down = down;
                ImGui_ImplSDL3_ProcessEvent(&k);
            }
        }
        ImGui_ImplVulkan_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        // (the launcher is narrow: its fonts a little smaller than the F12 menu's at the same height)
        g_scale = ui_scale(scaler, io.DisplaySize.y * 0.86f);
        ImGui::NewFrame();
        float s = g_scale;
        // (the 60 fps mode: runtime/hle/swsh60.c knows the build; before the game files are set up, offered)
        bool known = !setup_ready() || swsh60_supported("extracted/exefs");
        const char *names[NTABS] = {T("Game", "Jogo"), T("Graphics", "Gráficos"), T("Image and sound", "Imagem e som"),
                                    T("Controls", "Controles"), T("Multiplayer", "Multijogador"), "Mods"};
        if (!ui_text_busy()) ui_tabs_begin(&tab, NTABS);  // (L1 / R1 on a controller: the page before / after)

        ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
        ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(bg[0], bg[1], bg[2], 1));
        ImGui::Begin("##launcher", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                             ImGuiWindowFlags_NoBringToFrontOnFocus);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
        ui_window_backdrop();
        float pad = 22 * s, side_w = 270 * s;
        g_drag_h = 70 * s, g_buttons_w = 120 * s;

        // ---- the sidebar: the icon and the name, the pages, Play
        ImGui::PushStyleColor(ImGuiCol_ChildBg, side_bg);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
        ImGui::BeginChild("##side", ImVec2(side_w, 0), ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened,
                          ImGuiWindowFlags_NoScrollbar);
        {
            {   // the icon and the name in two lines beside it, both centred on one height (Baloo's lines are tall:
                // the two are drawn closer than its line height)
                ImGui::PushFont(fonts.title);
                float fs = ImGui::GetFontSize(), step = fs * 0.78f, block = fs * 1.75f;
                ImVec2 p = ImGui::GetCursorScreenPos();
                ImDrawList *dl = ImGui::GetWindowDrawList();
                if (icon) dl->AddImage(icon, p, ImVec2(p.x + block, p.y + block));
                float tx = p.x + block + 12 * s, ty = p.y + (block - step - fs) * 0.5f;
                dl->AddText(ImGui::GetFont(), fs, ImVec2(tx, ty), ImGui::GetColorU32(UI_GOLD), "SwSh");
                dl->AddText(ImGui::GetFont(), fs, ImVec2(tx, ty + step), ImGui::GetColorU32(UI_GOLD), "Recomp");
                ImGui::PopFont();
                ImGui::Dummy(ImVec2(side_w - pad * 2, block));
            }
            ImGui::TextDisabled("v" RT_APP_VERSION);
            ImGui::Spacing();
            // the pages: pills as tall as the rows, the current one yellow, a white one under the cursor; the names on
            // the rows' text inset
            float row_h = ImGui::GetFrameHeight(), in = ui_inset();
            for (int t = 0; t < NTABS; t++) {
                ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + ImGui::GetContentRegionAvail().x, a.y + row_h);
                ImGui::PushID(t);
                // (EnableNav: without it the pages can't be reached with the keyboard alone)
                if (ImGui::InvisibleButton("##nav", ImVec2(b.x - a.x, row_h), ImGuiButtonFlags_EnableNav)) tab = t;
                ImGui::PopID();
                ImDrawList *dl = ImGui::GetWindowDrawList();
                bool hot = ui_hot(a, b);
                if (tab == t || hot) ui_pill(dl, a, b, tab == t);
                ImVec2 ts = ImGui::CalcTextSize(names[t]);
                dl->AddText(ImVec2(a.x + in, a.y + (row_h - ts.y) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), names[t]);
            }
            float play_h = 64 * s;
            // the shader preparation, above Play: a bar, the share done and the time left (nvn/vulkan/prep.c)
            int prep = ready ? shader_prep_state() : 0;
            float prep_frac = 0;
            bool preparing = prep == 1 && shader_prep_progress(&prep_frac) == 1;
            float card_h = preparing ? ImGui::GetTextLineHeightWithSpacing() * 2 + 20 * s : 0;
            ImGui::SetCursorPosY(fmaxf(ImGui::GetCursorPosY(), ImGui::GetWindowHeight() - pad - play_h - card_h));
            if (preparing) {  // (two short lines: the sidebar is narrow)
                float eta = shader_prep_eta();
                char line[64];
                if (eta < 0) snprintf(line, sizeof line, "%.0f%%", prep_frac * 100);
                else if (eta < 90) snprintf(line, sizeof line, "%.0f%%  ·  ~%.0f s", prep_frac * 100, eta);
                else snprintf(line, sizeof line, "%.0f%%  ·  ~%.0f min", prep_frac * 100, ceilf(eta / 60));
                ImGui::TextUnformatted(T("Preparing shaders", "Preparando shaders"));
                ImGui::TextDisabled("%s", line);
                ImGui::ProgressBar(prep_frac, ImVec2(-FLT_MIN, 6 * s), "");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s", T("Every shader of the game is compiled for your GPU, once (again after a driver update). "
                                              "Play now and the game may stutter until it's done.",
                                              "Todo shader do jogo é compilado para a sua GPU, uma vez (de novo depois de atualizar o driver). "
                                              "Se jogar agora, o jogo pode engasgar até terminar."));
                ImGui::Dummy(ImVec2(0, 8 * s));
            }
            ImGui::PushStyleColor(ImGuiCol_Button, gold);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, gold_hover);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, gold_hover);
            ImGui::PushStyleColor(ImGuiCol_Text, gold_text);
            ImGui::PushFont(fonts.title);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
            ImGui::BeginDisabled(!ready || making);
            if (frame == 0 && ready) ImGui::SetKeyboardFocusHere();
            if (ImGui::Button(making ? T("Starting...##play", "Iniciando...##play") : T("Play##play", "Jogar##play"), ImVec2(-FLT_MIN, play_h))) {
                if (preparing) ImGui::OpenPopup("##prepwarn");
                else pressed = true;
            }
            ImGui::EndDisabled();
            ImGui::PopStyleVar();
            ImGui::PopFont();
            ImGui::PopStyleColor(4);
            // Play while the shaders are being prepared: say what that costs (the preparation goes on, slower, in game)
            ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
            ImGui::SetNextWindowSize(ImVec2(420 * s, 0));
            if (ImGui::BeginPopupModal("##prepwarn", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize)) {
                ImGui::PushTextWrapPos(0);
                ImGui::Text(g_pt ? "Os shaders ainda estão sendo preparados (%.0f%%)." : "The shaders are still being prepared (%.0f%%).",
                            prep_frac * 100);
                ImGui::TextUnformatted(T("The game can stutter the first time it meets an effect or an area until it's done. "
                                         "The preparation goes on in the background, more slowly.",
                                         "O jogo pode engasgar na primeira vez que encontrar um efeito ou uma área até terminar. "
                                         "A preparação continua em segundo plano, mais devagar."));
                ImGui::PopTextWrapPos();
                ImGui::Spacing();
                float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
                if (ImGui::Button(T("Wait", "Esperar"), ImVec2(bw, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
                ImGui::SameLine();
                if (ImGui::Button(T("Play anyway", "Jogar mesmo assim"), ImVec2(bw, 0))) { pressed = true; ImGui::CloseCurrentPopup(); }
                ImGui::EndPopup();
            }
            if (!ready && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s", T("Set up the game files first (Game page).", "Configure os arquivos do jogo antes (página Jogo)."));
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        // ---- the page
        ImGui::SameLine(0, 0);
        float cpad = 24 * s;  // (the content's sides: room for the cursor's arrow at the rows' left end)
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(cpad, pad));
        ImGui::BeginChild("##content", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened,
                          ImGuiWindowFlags_NoScrollbar);
        {
            ui_title(fonts.title, names[tab]);
            {   // the window's buttons in its top right corner, side by side on one line (placed, not flowed after the title)
                ImVec2 back = ImGui::GetCursorScreenPos(), wp = ImGui::GetWindowPos();
                float bsz = 40 * s, gap = 6 * s, x = wp.x + ImGui::GetWindowWidth() - cpad - bsz * 2 - gap, y = wp.y + pad * 0.6f;
                ImGui::SetCursorScreenPos(ImVec2(x, y));
                if (window_button("##min", false, bsz)) SDL_MinimizeWindow(win);
                ImGui::SetCursorScreenPos(ImVec2(x + bsz + gap, y));
                if (window_button("##close", true, bsz)) exit(0);
                ImGui::SetCursorScreenPos(back);
            }
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 16 * s - ImGui::GetStyle().ItemSpacing.y);  // (16 px to the page)
            ui_page_begin("##page", ImVec2(0, 0));
            if (tab == TAB_GAME) {
                game_files_section(win);
                ui_heading(T("Options", "Opções"));
                // A / B and X / Y by the layout's positions (runtime/hle/bindings.c bind_set_layout)
                // (Let's Go's wild battles and controller-screen skip hook its code: not here)
                const char *ol[] = {T("Controller layout", "Layout do controle")};
                float ox = ui_label_x(ol, 1);
                const char *lay[] = {"Nintendo", "Xbox", T("Western (A / B only)", "Ocidental (só A / B)")};
                int lv = bind_layout();
                ui_row(ol[0], ox);
                if (ui_combo("##padlayout", &lv, lay, 3)) bind_set_layout(lv);
                ui_tip(T("Which controller buttons are A / B and X / Y. Nintendo: A right, B bottom. Xbox: A bottom, B right, as the letters on an Xbox controller. Western: A bottom and B right, X and Y where Nintendo has them. The button prompts follow.",
                         "Quais botões do controle são A / B e X / Y. Nintendo: A à direita, B embaixo. Xbox: A embaixo, B à direita, como as letras de um controle de Xbox. Ocidental: A embaixo e B à direita, X e Y onde a Nintendo os põe. Os ícones dos botões acompanham."));
            } else if (tab == TAB_GRAPHICS) {
                const char *extra[] = {T("Resolution", "Resolução"), T("Fullscreen", "Tela cheia")};
                float x = ui_graphics_x(extra, 2);
                ui_row(extra[0], x);
                ui_combo("##res", &res, g_pt ? res_pt : res_en, 5);
                ui_toggle("##full", extra[1], x, &full);
                ui_tip(T("When the game starts.", "Ao começar o jogo."));
                ui_group_gap();
                ui_page_graphics(x, known);
            } else if (tab == TAB_IMAGE) {
                ui_page_image_sound();
            } else if (tab == TAB_CONTROLS) {
                keys_section();
            } else if (tab == TAB_MULTIPLAYER) {
                // (just opened with the keyboard or a controller: the cursor on its first setting, as in the F12 menu)
                if (shown_tab != tab && ImGui::GetIO().NavVisible) ImGui::SetKeyboardFocusHere();
                ui_page_multiplayer_settings();
            } else {
                included_section(making);
                mods_section(win, inst);
            }
            shown_tab = tab;
            ui_page_end();
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::End();
        osk_draw(fonts.big, s);  // (typing with a controller: the Multiplayer page's fields)

        ui_frame_end();
        ImGui::Render();
        ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), (VkCommandBuffer)vk_frame_cmd());
        bool shot = shot_at && ++frame == shot_at;
        if (!shot_at) frame++;
        vk_frame_end(shot ? (getenv("LARECOMP_SHOT_PATH") ? getenv("LARECOMP_SHOT_PATH") : "build/launcher.png") : NULL);
        if (shot) exit(0);
    }
    g_settings.res_height = res_lines[res];
    g_settings.fullscreen = full;
    settings_apply_levels();  // (the upscaler follows the anti-aliasing)
    g_settings.wild_battle = wildb;
    g_settings.skip_controller = skipc;
    mods_active(g_settings.mod, sizeof g_settings.mod);
    settings_save();
    vk_imgui_backend_shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext(ctx);
    ImGui::SetCurrentContext(prev_ctx);
    window_as_game(win);
}
