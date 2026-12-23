#include "multiplayer_ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"
#include "osk.h"
#include "settings_ui.h"

extern "C" {
#include "settings.h"
#include "vnet.h"
void settings_save(void);
}

// ------------------------------------------------------------------ pieces
// Text straight on the blue background, where the shared grey and red fall short of a 4.5:1 contrast: darker ones here
static void background_text(const ImVec4 &color, const char *text) {
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

static void note(const char *text) { background_text(ImVec4(0.16f, 0.26f, 0.41f, 1), text); }
static void error_note(const char *text) { background_text(ImVec4(0.56f, 0.06f, 0.05f, 1), text); }

// A text field on a row, saved once the player leaves it: saving on every key would write the file for each letter
static void text_row(const char *label, const char *id, float x, char *buf, size_t size, const char *hint) {
    static ImGuiID unsaved;
    ui_row(label, x);
    ImGui::PushStyleColor(ImGuiCol_Border, UI_HEADING);  // (the style's pale edge is too faint to show where the field is)
    bool changed = ui_input_text(id, buf, size, 0, hint, label);
    ImGui::PopStyleColor();
    ImGuiID field = ImGui::GetItemID();
    if (changed) unsaved = field;
    if (unsaved == field && !ImGui::IsItemActive()) {
        settings_save();
        unsaved = 0;
    }
}

// A row to read, not to change. It can still take the cursor, so a controller reaches its description too.
static void info_row(const char *label, const char *id, float x, const char *value, const char *description) {
    ui_row(label, x);
    ui_value_button(id, value, 0, ImGuiButtonFlags_EnableNav);
    ui_tip(description);
}

// ------------------------------------------------------------------ this PC's addresses
// Asked again now and then: Tailscale may be turned on while the page is open
static const VnetHostAddresses &host_addresses(void) {
    static VnetHostAddresses addresses;
    static double next_check;
    double now = ImGui::GetTime();
    if (now >= next_check) {
        addresses = vnet_host_addresses();
        next_check = now + 3;
    }
    return addresses;
}

static void address_row(const char *label, const char *address, float x, const char *description) {
    static char copied[16];
    static double copied_until;
    bool just_copied = !strcmp(copied, address) && ImGui::GetTime() < copied_until;
    const char *copy = UI_T("Copy", "Copiar", "Копировать"), *done = UI_T("Copied", "Copiado", "Скопировано");
    // (as wide as the longer word, so the button keeps its size)
    float button_w = fmaxf(ImGui::CalcTextSize(copy).x, ImGui::CalcTextSize(done).x) + ui_inset() * 2;

    ui_row(label, x);
    ImGui::TextUnformatted(address);
    ImGui::SameLine(ImGui::GetWindowWidth() - button_w);
    ImGui::PushID(label);
    ImGui::PushStyleColor(ImGuiCol_Border, UI_HEADING);
    // (### keeps the button the same one while its word changes, so it keeps the cursor)
    char text[64];
    snprintf(text, sizeof text, "%s###copy", just_copied ? done : copy);
    if (ImGui::Button(text, ImVec2(button_w, 0))) {
        ImGui::SetClipboardText(address);
        snprintf(copied, sizeof copied, "%s", address);
        copied_until = ImGui::GetTime() + 2;
    }
    ImGui::PopStyleColor();
    ImGui::PopID();
    ui_tip(description);
}

static void addresses_section(float x) {
    const VnetHostAddresses &own = host_addresses();
    ui_heading(UI_T("Your addresses, to give a friend", "Seus endereços, para passar a um amigo", "Ваши адреса, чтобы дать другу"));
    if (own.tailscale[0])
        address_row("Tailscale", own.tailscale, x,
                    UI_T("For a friend on the internet who is on your Tailscale network.",
                         "Para um amigo na internet que está na sua rede Tailscale.",
                         "Для друга в интернете, подключённого к вашей сети Tailscale."));
    if (own.local[0])
        address_row(UI_T("This network", "Esta rede", "Эта сеть"), own.local, x,
                    UI_T("Only works on the same home network. Needed only if a friend there doesn't show up by themselves.",
                         "Só funciona na mesma rede local. Use apenas se um amigo nela não aparecer sozinho.",
                         "Работает только в одной домашней сети. Нужен, только если друг в ней не появился сам."));
    if (!own.tailscale[0] && !own.local[0])
        note(UI_T("This PC isn't connected to a network.", "Este PC não está conectado a uma rede.", "Этот компьютер не подключён к сети."));
    else if (!own.tailscale[0])
        note(UI_T("To play over the internet, you can both use Tailscale. Your address appears here when it's on.",
                  "Para jogar pela internet, vocês dois podem usar o Tailscale. Seu endereço aparece aqui quando ele está ligado.",
                  "Для игры через интернет вы оба можете использовать Tailscale. Когда он включён, ваш адрес появится здесь."));
}

// ------------------------------------------------------------------ the pages
static const char *room_label(void) { return UI_T("Room name", "Nome da sala", "Название комнаты"); }

void ui_page_multiplayer_settings(void) {
    const char *l_switch = UI_T("Multiplayer", "Multijogador", "Сетевая игра");
    const char *l_friend = UI_T("Friend's address", "Endereço do amigo", "Адрес друга");
    const char *labels[] = {l_switch, room_label(), l_friend};
    float x = ui_label_x(labels, 3);

    bool on = g_settings.multiplayer;
    if (ui_toggle("##multiplayer", l_switch, x, &on)) {
        g_settings.multiplayer = on;
        settings_save();
    }
    ui_tip(UI_T("Trade and battle with other copies of this port, through Y-Comm's local wireless. It can't reach Nintendo's servers.",
                "Troque e batalhe com outras cópias deste port, pela comunicação local do Y-Comm. Não acessa os servidores da Nintendo.",
                "Обмены и бои с другими копиями этого порта через локальную связь Y-Comm. К серверам Nintendo не подключается."));

    const char *turn_on = UI_T("Turn on Multiplayer first.", "Ligue o Multijogador antes.", "Сначала включите сетевую игру.");
    ImGui::BeginDisabled(!on);
    text_row(room_label(), "##room", x, g_settings.multiplayer_room, sizeof g_settings.multiplayer_room, NULL);
    ui_tip(!on ? turn_on
               : UI_T("Keeps your group apart from others. It isn't a password: anyone who knows the name can join.",
                      "Separa o seu grupo dos outros. Não é uma senha: quem souber o nome pode entrar.",
                      "Отделяет вашу группу от других. Это не пароль: войти может любой, кто знает название."));
    note(UI_T("Players with the same room name see each other. On the same home network, that's all you need.",
              "Jogadores com o mesmo nome de sala se veem. Na mesma rede local, isso basta.",
              "Игроки с одинаковым названием комнаты видят друг друга. В одной домашней сети больше ничего не нужно."));

    ui_heading(UI_T("Play over the internet", "Jogar pela internet", "Игра через интернет"));
    text_row(l_friend, "##friend", x, g_settings.multiplayer_peers, sizeof g_settings.multiplayer_peers, "100.101.102.103");
    ui_tip(!on ? turn_on
               : UI_T("The address your friend sees on this page. For several friends, put a comma between the addresses.",
                      "O endereço que seu amigo vê nesta página. Para vários amigos, separe os endereços com vírgula.",
                      "Адрес, который ваш друг видит на этой странице. Несколько адресов разделяйте запятой."));
    if (on && !vnet_peers_valid(g_settings.multiplayer_peers))
        error_note(UI_T("This address isn't complete or has a typo. It should look like 100.101.102.103.",
                        "Este endereço está incompleto ou tem um erro. Ele deve ser como 100.101.102.103.",
                        "Адрес неполный или содержит ошибку. Он должен выглядеть так: 100.101.102.103."));
    else
        note(UI_T("Only one of you has to enter the other's address.", "Só um de vocês precisa digitar o endereço do outro.",
                  "Достаточно, чтобы адрес ввёл один из вас."));
    addresses_section(x);
    ImGui::EndDisabled();
}

static void players_text(char *out, size_t size) {
    int n = vnet_peer_count();
    // (Russian has three plural forms: a wording that needs none)
    const char *one = UI_T("%d player connected", "%d jogador conectado", "Подключено игроков: %d");
    const char *many = UI_T("%d players connected", "%d jogadores conectados", "Подключено игроков: %d");
    if (n) snprintf(out, size, n == 1 ? one : many, n);
    else snprintf(out, size, "%s", UI_T("Nobody connected yet", "Ninguém conectado ainda", "Пока никого нет"));
}

void ui_page_multiplayer_status(void) {
    const char *l_status = UI_T("Status", "Estado", "Состояние");
    const char *labels[] = {l_status, room_label()};
    float x = ui_label_x(labels, 2);
    const char *where = UI_T("To change multiplayer settings, use the start screen before you press Play.",
                             "Para mudar o multijogador, use a tela inicial antes de clicar em Jogar.",
                             "Настройки сетевой игры меняются на начальном экране, до запуска игры.");
    if (!g_settings.multiplayer) {
        info_row(l_status, "##status", x, UI_T("Off", "Desligado", "Выкл."), where);
        note(where);
        return;
    }
    if (!vnet_local_ip()) {
        info_row(l_status, "##status", x, UI_T("Not working", "Não funciona", "Не работает"), where);
        error_note(UI_T("Multiplayer couldn't start. Close other copies of the game, then start this one again.",
                        "O multijogador não iniciou. Feche outras cópias do jogo e abra esta de novo.",
                        "Сетевая игра не запустилась. Закройте другие копии игры и запустите эту снова."));
        return;
    }
    char players[64];
    players_text(players, sizeof players);
    info_row(l_status, "##status", x, players,
             UI_T("Players in your room with the game open. To trade or battle, open Y-Comm and use local communication.",
                  "Jogadores na sua sala com o jogo aberto. Para trocar ou batalhar, abra o Y-Comm e use a comunicação local.",
                  "Игроки в вашей комнате с открытой игрой. Для обмена или боя откройте Y-Comm и выберите локальную связь."));
    const char *room = g_settings.multiplayer_room;
    info_row(room_label(), "##room", x, room[0] ? room : UI_T("None", "Nenhum", "Нет"), where);
    note(where);
    addresses_section(x);
}
