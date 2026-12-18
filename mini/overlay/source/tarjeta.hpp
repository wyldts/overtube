// Tarjeta de reproducción, como la de Android: arriba a la derecha y pequeña,
// para no tapar el juego. Se abre con su combo (por defecto L3 + R3) sin pasar
// por las listas: miniatura, título, canal, barra de progreso que se arrastra,
// -10 s, pausa, +10 s, siguiente y ajustes.
// Se cierra con B, con el mismo combo o tocando fuera. Abierta encima de la
// ventana flotante, al cerrarla vuelve la ventana; si no, el overlay se oculta
// y la tarjeta se queda arriba de la pila (al volver con su combo sale al
// momento; con el de OverTube se quita y sale lo de debajo).
// Va incluido al final de main.cpp (usa sus utilidades y las de youtube.hpp).

namespace card {
    constexpr int kLayerX = kScreenW - kLayerW;  // la capa (448) pegada a la derecha
    constexpr int kX = 16;                       // la tarjeta dentro de la capa
    constexpr int kY = 16;
    constexpr int kW = kLayerW - 2 * kX;
    constexpr int kH = 226;
    constexpr int kPad = 14;
    constexpr int kThumbW = 128;
    constexpr int kThumbH = 72;
    constexpr int kBarY = kY + 114;              // centro de la barra de progreso
    constexpr int kButtonsY = kY + 172;          // centro de la fila de botones
    constexpr u64 kSeekGapNs = 350 * kMsNs;      // entre órdenes (cmd.txt guarda solo la última)

    enum class Leave { Restore, ToOverTube, ToSettings };
    void Open();
    void Close();
    void LeaveCard(Leave how);
    bool g_open = false;     // hay una tarjeta en la pila (delante)
    bool g_refresh = false;  // vuelve a verse: leer el estado ya
}

class CardGui;

class CardElement : public tsl::elm::Element {
public:
    explicit CardElement(CardGui* gui) : m_gui(gui) {}
    void draw(tsl::gfx::Renderer* renderer) override;
    void layout(u16 parentX, u16 parentY, u16 parentWidth, u16 parentHeight) override {
        this->setBoundaries(parentX, parentY, parentWidth, parentHeight);
    }

private:
    CardGui* m_gui;
};

class CardGui : public tsl::Gui {
public:
    explicit CardGui(bool over_pip) : m_over_pip(over_pip) {
        card::g_open = true;
        tsl::cfg::CardOpen = true;
        tsl::cfg::CustomTouch = true;
        tsl::cfg::TouchEdgeCount = 0;  // los toques de antes no son de la tarjeta
    }
    ~CardGui() override {
        card::g_open = false;
        tsl::cfg::CardOpen = false;
        tsl::cfg::CustomTouch = false;
        tsl::gfx::Renderer::setLayerPos(0, 0);
        g_layer_x = -1;
    }

    bool OverPip() const { return m_over_pip; }

    tsl::elm::Element* createUI() override { return new CardElement(this); }

    void update() override {
        // Lo pedido con los botones (handleInput) se hace aquí: puede quitar
        // esta tarjeta de la pila, y después ya no se toca nada de ella.
        if (m_action != Action::None) {
            const Action action = m_action;
            m_action = Action::None;
            if (Run(action)) return;
        }
        UpdateCanvas(false);
        PlaceLayer();
        const u64 now = NowNs();
        if (card::g_refresh) {
            card::g_refresh = false;
            m_next_state = 0;
        }
        if (now >= m_next_state) {
            m_next_state = now + 500 * kMsNs;
            m_state = ReadState();
            m_state_at = now;
            if (m_state.thumb != m_thumb_id) {
                m_thumb_id = m_state.thumb;
                if (m_thumb_id.empty() || !LoadThumbnail(card::kThumbW, card::kThumbH, m_thumb)) {
                    m_thumb.clear();
                }
            }
        }
        if (HandleTouch(now)) return;
        PumpSeek(now);
    }

    bool handleInput(u64 keysDown, u64, const HidTouchState&, HidAnalogStickState,
                     HidAnalogStickState) override {
        if (keysDown & HidNpadButton_B) m_action = Action::Close;
        else if (keysDown & HidNpadButton_A) m_action = Action::Toggle;
        else if (keysDown & HidNpadButton_AnyLeft) m_action = Action::Back;
        else if (keysDown & HidNpadButton_AnyRight) m_action = Action::Forward;
        else if (keysDown & HidNpadButton_R) m_action = Action::Next;
        else if (keysDown & HidNpadButton_Y) m_action = Action::Settings;
        else if (keysDown & HidNpadButton_X) m_action = Action::OverTube;
        return true;  // la tarjeta se queda con todos los botones
    }

    void Draw(tsl::gfx::Renderer* r);

private:
    enum class Action { None, Close, Toggle, Back, Forward, Next, Settings, OverTube };

    // true si la tarjeta salió de la pila (no tocar nada más).
    bool Run(Action action) {
        switch (action) {
        case Action::Close: card::Close(); return !card::g_open;
        case Action::Settings: card::LeaveCard(card::Leave::ToSettings); return true;
        case Action::OverTube: card::LeaveCard(card::Leave::ToOverTube); return true;
        case Action::Toggle:
            SendNow("toggle");
            if (m_state.state == "playing") m_state.state = "paused";
            else if (m_state.state == "paused") m_state.state = "playing";
            break;
        case Action::Back: m_seek_s -= 10; break;
        case Action::Forward: m_seek_s += 10; break;
        case Action::Next:
            SendNow("next");
            m_state.state = "loading";
            break;
        default: break;
        }
        return false;
    }

    void PlaceLayer() {
        if (tsl::cfg::FramebufferWidth != kLayerW) return;  // aún en la pantalla completa
        if (g_layer_x != card::kLayerX) {
            g_layer_x = card::kLayerX;
            tsl::gfx::Renderer::setLayerPos(static_cast<u16>(card::kLayerX * 3 / 2), 0);
        }
    }

    // Órdenes al Mini: cmd.txt guarda solo la última, así que se espacian.
    void SendNow(const char* command) {
        const u64 now = NowNs();
        if (now - m_last_sent < card::kSeekGapNs) {
            svcSleepThread(card::kSeekGapNs - (now - m_last_sent));
        }
        SendCommand(command);
        m_last_sent = NowNs();
        m_next_state = m_last_sent + 400 * kMsNs;  // que se vea el cambio pronto
    }
    // Los saltos se juntan (varios toques seguidos = un salto) y se mandan juntos.
    void PumpSeek(u64 now) {
        if (m_seek_s == 0 || now - m_last_sent < card::kSeekGapNs) return;
        char text[32];
        std::snprintf(text, sizeof(text), "seek %d", m_seek_s);
        SendCommand(text);
        m_last_sent = now;
        // Mientras llega el estado nuevo, se muestra ya donde irá.
        m_state.position_ms = PositionMs(now) + static_cast<long long>(m_seek_s) * 1000;
        m_state_at = now;
        m_seek_s = 0;
        m_next_state = now + 600 * kMsNs;
    }

    long long DurationMs() const { return m_state.duration_s * 1000; }
    bool Seekable() const { return !m_state.live && m_state.duration_s > 0; }
    long long PositionMs(u64 now) const {
        long long position = m_state.position_ms;
        if (m_state.state == "playing") {
            position += static_cast<long long>((now - m_state_at) / kMsNs);
        }
        position += static_cast<long long>(m_seek_s) * 1000;
        const long long duration = DurationMs();
        if (duration > 0 && position > duration) position = duration;
        return position < 0 ? 0 : position;
    }

    // --- Táctil (coordenadas de la pantalla, 1280x720) -----------------------
    static int ScreenX(int card_x) { return card::kLayerX + card_x; }
    static bool InCard(int sx, int sy) {
        return sx >= ScreenX(card::kX) && sx < ScreenX(card::kX + card::kW) &&
               sy >= card::kY && sy < card::kY + card::kH;
    }
    static int BarLeft() { return card::kX + card::kPad; }
    static int BarRight() { return card::kX + card::kW - card::kPad; }
    static bool OnBar(int sx, int sy) {
        const int x = sx - card::kLayerX;
        return x >= BarLeft() - 8 && x <= BarRight() + 8 && std::abs(sy - card::kBarY) <= 16;
    }
    long long BarToMs(int sx) const {
        const int x = Clamp(sx - card::kLayerX, BarLeft(), BarRight());
        return DurationMs() * (x - BarLeft()) / std::max(1, BarRight() - BarLeft());
    }
    static int ButtonX(int index) { return card::kX + card::kW * (2 * index + 1) / 10; }

    // true si la tarjeta salió de la pila.
    bool HandleTouch(u64 now) {
        for (std::size_t i = 0; i < tsl::cfg::TouchEdgeCount; ++i) {
            const tsl::cfg::TouchEdge edge = tsl::cfg::TouchEdges[i];
            if (edge.down) {
                if (!InCard(edge.x, edge.y)) {
                    // Fuera de la tarjeta: se cierra (el toque no sigue a nada más).
                    tsl::cfg::TouchEdgeCount = 0;
                    card::Close();
                    return !card::g_open;
                }
                m_touching = true;
                m_scrubbing = Seekable() && OnBar(edge.x, edge.y);
                m_touch_x = edge.x;
                m_touch_y = edge.y;
                if (m_scrubbing) m_scrub_ms = BarToMs(edge.x);
            } else if (m_touching) {
                m_touching = false;
                if (m_scrubbing) {
                    m_scrubbing = false;
                    // Salto relativo: el Mini solo sabe "seek N" (segundos).
                    const long long delta_ms = m_scrub_ms - PositionMs(now);
                    m_seek_s += static_cast<int>(delta_ms / 1000);
                } else {
                    Tap(m_touch_x - card::kLayerX, m_touch_y);
                }
            }
        }
        tsl::cfg::TouchEdgeCount = 0;
        if (m_scrubbing && tsl::cfg::PassthroughTouch.count > 0) {
            m_scrub_ms = BarToMs(static_cast<int>(tsl::cfg::PassthroughTouch.touches[0].x));
        }
        // La acción del toque se hace en la vuelta siguiente (como los botones).
        return false;
    }

    void Tap(int x, int y) {
        if (std::abs(y - card::kButtonsY) > 30) return;
        static constexpr Action kRow[] = {Action::Back, Action::Toggle, Action::Forward,
                                          Action::Next, Action::Settings};
        for (int i = 0; i < 5; ++i) {
            if (std::abs(x - ButtonX(i)) <= 34) {
                m_action = kRow[i];
                return;
            }
        }
    }

    bool m_over_pip;
    Action m_action = Action::None;
    MiniState m_state;
    u64 m_state_at = 0;
    u64 m_next_state = 0;
    u64 m_last_sent = 0;
    int m_seek_s = 0;
    std::string m_thumb_id;
    std::vector<u16> m_thumb;
    bool m_touching = false;
    bool m_scrubbing = false;
    int m_touch_x = 0;
    int m_touch_y = 0;
    long long m_scrub_ms = 0;
};

void CardElement::draw(tsl::gfx::Renderer* renderer) { m_gui->Draw(renderer); }

void CardGui::Draw(tsl::gfx::Renderer* r) {
    r->fillScreen(tsl::Color(0, 0, 0, 0));  // la capa no se borra sola (quedaría lo de antes)
    if (tsl::cfg::FramebufferWidth != kLayerW) return;  // cambiando de tamaño
    using namespace card;
    const u64 now = NowNs();

    DrawShadow(r, kX, kY, kW, kH);
    FillRoundRect(r, kX, kY, kW, kH, 16, r->a(tsl::Color(0x1, 0x1, 0x1, 0xE)));

    // Miniatura, estado, título y canal.
    const s32 tx = kX + kPad;
    const s32 ty = kY + kPad;
    if (!m_thumb.empty()) {
        BlitScaled(r, m_thumb.data(), kThumbW, kThumbH, tx, ty, kThumbW, kThumbH);
    } else {
        r->drawRect(tx, ty, kThumbW, kThumbH, r->a(tsl::Color(0x3, 0x3, 0x3, 0xF)));
    }
    const s32 text_x = tx + kThumbW + 12;
    const int text_w = kX + kW - kPad - text_x;
    const bool has_video = !m_state.video_id.empty();
    if (m_state.live && (m_state.state == "playing" || m_state.state == "paused")) {
        r->drawString("EN DIRECTO", false, text_x, ty + 14, 13, r->a(yt::kRed));
    } else {
        r->drawString(StateLabel(m_state.state, has_video), false, text_x, ty + 14, 13,
                      r->a(yt::kText2));
    }
    const std::string title = has_video ? m_state.title : std::string("Nada sonando");
    const std::vector<std::string> lines = yt::Wrap(r, title, 17, text_w, 2);
    for (std::size_t i = 0; i < lines.size(); ++i) {
        r->drawString(lines[i].c_str(), false, text_x, ty + 38 + static_cast<s32>(i) * 21, 17,
                      r->a(yt::kText));
    }
    if (has_video) {
        const std::string author = yt::Ellipsize(r, m_state.author, 14, text_w);
        r->drawString(author.c_str(), false, text_x, ty + 80, 14, r->a(yt::kText2));
    }

    // Barra de progreso (se arrastra con el dedo).
    const s32 bar_x = kX + kPad;
    const s32 bar_w = kW - 2 * kPad;
    const long long duration = DurationMs();
    const long long position = m_scrubbing ? m_scrub_ms : PositionMs(now);
    int filled = 0;
    if (m_state.live) {
        filled = bar_w;
    } else if (duration > 0) {
        filled = static_cast<int>(static_cast<long long>(bar_w) * position / duration);
    }
    filled = Clamp(filled, 0, bar_w);
    const s32 bar_h = m_scrubbing ? 6 : 4;
    r->drawRect(bar_x, kBarY - bar_h / 2, bar_w, bar_h, r->a(tsl::Color(0x5, 0x5, 0x5, 0xF)));
    r->drawRect(bar_x, kBarY - bar_h / 2, filled, bar_h, r->a(yt::kRed));
    if (Seekable()) {
        FillCircle(r, bar_x + filled, kBarY, m_scrubbing ? 9 : 7, r->a(yt::kRed));
    }
    if (m_state.live) {
        r->drawString("EN DIRECTO", false, bar_x, kBarY + 24, 13, r->a(yt::kRed));
    } else if (has_video) {
        r->drawString(FormatTime(position / 1000).c_str(), false, bar_x, kBarY + 24, 13,
                      r->a(yt::kText2));
        const std::string total = FormatTime(m_state.duration_s);
        r->drawString(total.c_str(), false, bar_x + bar_w - yt::TextWidth(r, total, 13), kBarY + 24,
                      13, r->a(yt::kText2));
    }

    // Botones: -10, pausa/reproducir, +10, siguiente y ajustes.
    const tsl::Color white = r->a(kWhite);
    DrawSkipIcon(r, ButtonX(0), kButtonsY, 26, -1, white);
    FillCircle(r, ButtonX(1), kButtonsY, 25, white);
    const tsl::Color dark = r->a(tsl::Color(0x1, 0x1, 0x1, 0xF));
    if (m_state.state == "playing") {
        DrawPauseIcon(r, ButtonX(1), kButtonsY, 20, dark);
    } else if (m_state.state == "loading") {
        DrawSpinner(r, ButtonX(1), kButtonsY, 12);
    } else {
        DrawPlayIcon(r, ButtonX(1), kButtonsY, 22, dark);
    }
    DrawSkipIcon(r, ButtonX(2), kButtonsY, 26, 1, white);
    FillTriangle(r, ButtonX(3) - 4, kButtonsY, 18, 1, white);
    r->drawRect(ButtonX(3) + 6, kButtonsY - 10, 4, 21, white);
    DrawSettingsIcon(r, ButtonX(4), kButtonsY, white, r->a(tsl::Color(0x1, 0x1, 0x1, 0xE)));

    // Ayuda de los botones del mando.
    static const char* const kHint =
        " Pausa    10 s    Siguiente    Ajustes    OverTube";
    int hint_size = 13;
    while (hint_size > 10 && yt::TextWidth(r, kHint, hint_size) > bar_w) --hint_size;
    r->drawString(kHint, false, bar_x, kY + kH - 12, hint_size, r->a(yt::kText2));
}

namespace card {
    // Abrir: encima de la ventana flotante (que deja de soltar los botones al
    // juego mientras tanto) o de lo que haya.
    void Open() {
        if (g_open) return;
        const bool over_pip = tsl::cfg::Passthrough;
        if (over_pip) {
            tsl::cfg::Passthrough = false;
            tsl::cfg::PassthroughExit = false;
            tsl::hlp::requestForeground(true);
        }
        tsl::changeTo<CardGui>(over_pip);
    }

    // Quitarla de la pila y enseñar lo de debajo:
    // - Restore: la ventana flotante si estaba (si no, lo de debajo tal cual).
    // - ToOverTube / ToSettings: la pantalla de OverTube (o los ajustes); la
    //   ventana flotante, si estaba, se quita como con su botón de ampliar.
    void LeaveCard(Leave how) {
        if (!g_open) return;
        auto& gui = tsl::Overlay::get()->getCurrentGui();
        const bool over_pip = gui != nullptr && static_cast<CardGui*>(gui.get())->OverPip();
        tsl::goBack();  // la tarjeta
        if (over_pip) {
            if (how == Leave::Restore) {
                PipGui::EnterPassthrough();
                return;
            }
            tsl::goBack();  // la ventana (su destructor devuelve el táctil y la capa)
        }
        if (how == Leave::ToSettings) g_open_settings = true;  // lo abre lo de debajo
    }

    // Cerrar (B, su combo o tocar fuera): vuelve la ventana flotante, o se
    // oculta el overlay dejando la tarjeta arriba para la próxima vez.
    void Close() {
        if (!g_open) return;
        auto& gui = tsl::Overlay::get()->getCurrentGui();
        if (gui != nullptr && static_cast<CardGui*>(gui.get())->OverPip()) {
            LeaveCard(Leave::Restore);
        } else {
            tsl::Overlay::get()->hide();
        }
    }

    // Los combos (desde tesla.hpp): 2 = el de la tarjeta, 1 = el de OverTube
    // con la tarjeta delante.
    void HandleCombo(int request) {
        if (request == 2) {
            if (g_open) Close();
            else Open();
        } else if (request == 1 && g_open) {
            LeaveCard(Leave::ToOverTube);
        }
    }

    // Al mostrarse el overlay (estaba oculto).
    void OnShow(int request) {
        if (request == 2) {
            g_refresh = true;
            Open();  // si ya estaba delante, se queda
        } else if (g_open) {
            LeaveCard(Leave::ToOverTube);  // con el combo de OverTube: la pantalla de OverTube
        }
    }
}
