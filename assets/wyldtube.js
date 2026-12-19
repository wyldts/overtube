/*
 * WyldTube 1.8.0 — complemento de NxTube/TizenTube para YouTube en Switch.
 *
 *   - Ventana flotante (el minirreproductor "MP" de TizenTube): se arrastra
 *     con el dedo o se mueve con la cruceta, cambia de tamaño, recuerda su
 *     posición, oculta los subtítulos y al tocarla vuelve a pantalla completa.
 *   - Relevo con WyldTube Mini: al pulsar HOME con un vídeo en marcha (o con
 *     "Pasar al minirreproductor" en el panel), la parte nativa
 *     (WyldTube.cpp) le pasa el vídeo al sysmodule WyldTube Mini, que sigue
 *     con el audio y la ventana de vídeo aunque abras un juego. El Mini
 *     cierra YouTube en cuanto empieza a sonar, para poder abrir otro juego.
 *     Al volver a abrir YouTube, el vídeo continúa en el segundo en que iba.
 *   - Panel de ajustes y diagnóstico en español (R3 o ↑↑↓↓←→←→).
 *
 * Se evalúa después de TizenTube y no depende de su código interno, así que
 * sigue funcionando aunque NxTube actualice TizenTube por OTA.
 *
 * Escrito en ES5 a mano: Cobalt 19 (YouTube 1.x) no entiende sintaxis moderna.
 */
(function () {
    "use strict";

    if (window.__wyldtubeLoaded) {
        return;
    }
    window.__wyldtubeLoaded = true;

    var VERSION = "1.10.0";
    var CONFIG_KEY = "wyldtube.config.v1";

    // Ancho de la ventana flotante como fracción del ancho de pantalla (16:9).
    var SIZES = [0.2, 0.26, 0.32, 0.4, 0.5];
    var SIZE_NAMES = ["Muy pequeña", "Pequeña", "Mediana", "Grande", "Enorme"];

    // Códigos de tecla. Cobalt entrega los botones del mando como códigos
    // Starboard (0x8000 + n); los de TV se dejan como alternativa.
    var KEY = {
        LEFT: 37, UP: 38, RIGHT: 39, DOWN: 40,
        ENTER: 13, ESCAPE: 27, BACKSPACE: 8,
        PAGE_UP: 33, PAGE_DOWN: 34, PLUS: 187, MINUS: 189,
        YELLOW: 405,
        GP_A: 0x8000, GP_B: 0x8001,
        GP_L: 0x8004, GP_R: 0x8005, GP_ZL: 0x8006, GP_ZR: 0x8007,
        GP_MINUS: 0x8008, GP_PLUS: 0x8009,
        GP_L3: 0x800A, GP_R3: 0x800B,
        GP_UP: 0x800C, GP_DOWN: 0x800D, GP_LEFT: 0x800E, GP_RIGHT: 0x800F
    };

    var DIRECTION = {};
    DIRECTION[KEY.LEFT] = [-1, 0];
    DIRECTION[KEY.RIGHT] = [1, 0];
    DIRECTION[KEY.UP] = [0, -1];
    DIRECTION[KEY.DOWN] = [0, 1];
    DIRECTION[KEY.GP_LEFT] = [-1, 0];
    DIRECTION[KEY.GP_RIGHT] = [1, 0];
    DIRECTION[KEY.GP_UP] = [0, -1];
    DIRECTION[KEY.GP_DOWN] = [0, 1];

    var CONFIRM_KEYS = [KEY.ENTER, KEY.GP_A];
    var BACK_KEYS = [KEY.ESCAPE, KEY.BACKSPACE, KEY.GP_B];
    var GROW_KEYS = [KEY.GP_R, KEY.GP_ZR, KEY.GP_PLUS, KEY.PAGE_UP, KEY.PLUS];
    var SHRINK_KEYS = [KEY.GP_L, KEY.GP_ZL, KEY.GP_MINUS, KEY.PAGE_DOWN, KEY.MINUS];

    // Atajo alternativo para abrir el panel con solo la cruceta:
    // ↑ ↑ ↓ ↓ ← → ← →
    var PANEL_SEQUENCE = [KEY.UP, KEY.UP, KEY.DOWN, KEY.DOWN,
                          KEY.LEFT, KEY.RIGHT, KEY.LEFT, KEY.RIGHT];
    var PANEL_SEQUENCE_WINDOW_MS = 4000;

    var MOVE_STEP = 0.025;          // fracción de pantalla por pulsación
    var EDGE_MARGIN = 0.02;         // margen al pegar a los bordes
    var SNAP_DISTANCE = 0.05;       // distancia a la que actúa el imán
    var TICK_MS = 300;
    var FREEZE_THRESHOLD_MS = 2000;  // un hueco mayor = la app estuvo congelada
    var TAP_MAX_MS = 450;

    // Subtítulos: se buscan por nombre de clase o de etiqueta dentro del
    // reproductor, y además por estos selectores conocidos.
    var CAPTION_PATTERN = /caption|subtitle/i;
    var PLAYER_ROOT_SELECTORS = "ytlr-player, ytlr-player-container, " +
        ".html5-video-player";
    var KNOWN_CAPTION_SELECTORS = ".ytp-caption-window-container, " +
        ".caption-window, .captions-text, ytlr-captions-renderer, " +
        "ytlr-caption-window";

    var LIFECYCLE_EVENTS = ["visibilitychange", "webkitvisibilitychange",
                            "blur", "focus", "freeze", "resume",
                            "pagehide", "pageshow"];

    var STATUS_INTERVAL_MS = 3000;   // estado del vídeo para la parte nativa
    var SYNC_INTERVAL_MS = 1000;     // consulta de mensajes de la parte nativa
    var RESUME_MAX_AGE_MS = 120000;
    var OPEN_RETRY_MS = 5000;        // reintento al abrir el vídeo que tenía el Mini
    var OPEN_GIVE_UP_MS = 60000;
    var VIDEO_ID_PATTERN = /^[A-Za-z0-9_-]{11}$/;

    var DEFAULT_CONFIG = {
        handoffOnHome: true,
        closeOnHandoff: true,
        pipToMini: true,
        sizeIndex: 1,
        x: null,
        y: null,
        showFrame: true,
        snapToEdges: true,
        hotkeys: [KEY.YELLOW, KEY.GP_L3, KEY.GP_R3]
    };

    // ------------------------------------------------------------------
    // Configuración
    // ------------------------------------------------------------------

    function cloneDefaults() {
        var copy = {};
        for (var key in DEFAULT_CONFIG) {
            if (Object.prototype.hasOwnProperty.call(DEFAULT_CONFIG, key)) {
                var value = DEFAULT_CONFIG[key];
                copy[key] = value instanceof Array ? value.slice() : value;
            }
        }
        return copy;
    }

    function loadConfig() {
        var config = cloneDefaults();
        try {
            var stored = JSON.parse(window.localStorage.getItem(CONFIG_KEY) || "null");
            if (stored && typeof stored === "object") {
                for (var key in config) {
                    var sameType = Object.prototype.hasOwnProperty.call(stored, key) &&
                        typeof stored[key] === typeof config[key];
                    var savedCoordinate = (key === "x" || key === "y") &&
                        typeof stored[key] === "number";
                    if (sameType || savedCoordinate) {
                        config[key] = stored[key];
                    }
                }
            }
        } catch (error) {
            logDiagnostic("config ilegible: " + error);
        }
        if (!(config.hotkeys instanceof Array) || config.hotkeys.length === 0) {
            config.hotkeys = DEFAULT_CONFIG.hotkeys.slice();
        }
        config.sizeIndex = clamp(Math.round(config.sizeIndex), 0, SIZES.length - 1);
        return config;
    }

    function saveConfig() {
        try {
            window.localStorage.setItem(CONFIG_KEY, JSON.stringify(config));
        } catch (error) {
            logDiagnostic("no se pudo guardar: " + error);
        }
    }

    // ------------------------------------------------------------------
    // Utilidades
    // ------------------------------------------------------------------

    var diagnostics = [];
    var recentKeys = [];
    var panel = {
        open: false,
        element: null,
        selected: 0,
        learningHotkey: false
    };

    function now() {
        return Date.now ? Date.now() : new Date().getTime();
    }

    function clamp(value, min, max) {
        return value < min ? min : value > max ? max : value;
    }

    function contains(list, value) {
        for (var i = 0; i < list.length; i++) {
            if (list[i] === value) {
                return true;
            }
        }
        return false;
    }

    function logDiagnostic(message) {
        var date = new Date();
        var stamp = ("0" + date.getHours()).slice(-2) + ":" +
            ("0" + date.getMinutes()).slice(-2) + ":" +
            ("0" + date.getSeconds()).slice(-2);
        diagnostics.push(stamp + " " + message);
        if (diagnostics.length > 8) {
            diagnostics.shift();
        }
        if (panel.open) {
            renderPanel();
        }
    }

    function viewport() {
        return {
            width: window.innerWidth || document.documentElement.clientWidth || 1920,
            height: window.innerHeight || document.documentElement.clientHeight || 1080
        };
    }

    function swallow(event) {
        if (event.preventDefault) {
            event.preventDefault();
        }
        if (event.stopImmediatePropagation) {
            event.stopImmediatePropagation();
        } else if (event.stopPropagation) {
            event.stopPropagation();
        }
    }

    function keyName(code) {
        for (var name in KEY) {
            if (Object.prototype.hasOwnProperty.call(KEY, name) && KEY[name] === code) {
                return name;
            }
        }
        return code >= 0x8000 ? "0x" + code.toString(16) : String(code);
    }

    function isPipActive() {
        return window.isPipPlaying === true;
    }

    function getVideo() {
        return document.querySelector("video");
    }

    // ------------------------------------------------------------------
    // Puente con la parte nativa (WyldTube.cpp)
    // ------------------------------------------------------------------
    //
    // Cada orden es una petición a https://<orden>.wyldtube.invalid/ que el
    // hook de CSP atiende y bloquea: no sale nada a la red. El bloqueo puede
    // lanzar una excepción, que se ignora.

    // Se manda por XHR y además como imagen: si en esta versión de Cobalt
    // uno de los dos caminos no pasa por el hook de CSP, llega por el otro
    // (la parte nativa tolera recibir una orden dos veces).
    function sendControl(command) {
        var url = "https://" + command + ".wyldtube.invalid/";
        try {
            var request = new XMLHttpRequest();
            request.open("GET", url, true);
            request.send();
        } catch (error) {
            // Esperado: la petición se bloquea a propósito.
        }
        try {
            var image = new Image();
            image.src = url;
        } catch (error) {
            // Sin Image: queda el XHR.
        }
    }

    var pingCount = 0;

    // Comprueba que la parte nativa recibe las órdenes: contesta dejando
    // datos en window.__wyldtubePong.
    function pingNative() {
        pingCount++;
        sendControl("pg-" + pingCount);
    }

    function channelStatusText() {
        var pong = window.__wyldtubePong;
        if (!pingCount) {
            return "";
        }
        if (!pong) {
            return "Canal con la parte nativa: SIN RESPUESTA (las órdenes no llegan)";
        }
        return "Canal con la parte nativa: OK · " + pong.ordenes + " órdenes · " +
            pong.estados + " estados · tipo " + pong.tipo +
            (pong.ultimo ? " · último: " + pong.ultimo : "");
    }

    function miniInstalled() {
        var native = window.__wyldtubeNative;
        return !!(native && native.mini);
    }

    function nativeStatusText() {
        var native = window.__wyldtubeNative;
        if (!native) {
            return "sin módulo nativo";
        }
        return "nativo " + native.version + " · hooks " + native.hooks + "/4 · " +
            (native.mini ? "WyldTube Mini instalado" : "WyldTube Mini NO instalado") +
            (native.sd ? "" : " · sin acceso a la SD");
    }

    function formatTime(seconds) {
        seconds = Math.max(0, Math.floor(seconds || 0));
        var hours = Math.floor(seconds / 3600);
        var minutes = Math.floor(seconds / 60) % 60;
        var rest = ("0" + seconds % 60).slice(-2);
        return hours ? hours + ":" + ("0" + minutes).slice(-2) + ":" + rest :
            minutes + ":" + rest;
    }

    function hexEncode(text) {
        var out = "";
        for (var i = 0; i < text.length; i++) {
            var hex = text.charCodeAt(i).toString(16);
            out += hex.length < 2 ? "0" + hex : hex;
        }
        return out;
    }

    function currentVideoId() {
        var service = findPlayerService();
        var playback = service && service.loadedPlaybackConfig;
        var id = playback && playback.watchEndpoint && playback.watchEndpoint.videoId;
        if (typeof id === "string" && VIDEO_ID_PATTERN.test(id)) {
            return id;
        }
        return videoIdFromLocation();
    }

    // ------------------------------------------------------------------
    // Relevo con WyldTube Mini
    // ------------------------------------------------------------------

    var lastStatusKey = "";
    var lastStatusAt = 0;
    var lastSyncAt = 0;
    var missingIdLogged = false;
    var idFoundLogged = false;

    // Envía a la parte nativa qué vídeo suena y en qué segundo, para que
    // pueda pasárselo al Mini en cuanto se pulse HOME.
    function reportStatus(force) {
        var video = getVideo();
        var id = video ? currentVideoId() : null;
        if (!id) {
            if (video && !video.paused && !missingIdLogged) {
                // Suena algo y no se sabe qué: se deja constancia una vez.
                missingIdLogged = true;
                var hash = String((window.location && window.location.hash) || "");
                logNative("sin id svc=" + (findPlayerService() ? 1 : 0) + " " +
                          hash.slice(0, 16));
            }
            return;
        }
        if (!idFoundLogged) {
            idFoundLogged = true;
            logNative("video detectado " + id);
        }
        var playing = !video.paused && !video.ended;
        var key = id + (playing ? "1" : "0");
        var time = now();
        if (!force && key === lastStatusKey && time - lastStatusAt < STATUS_INTERVAL_MS) {
            return;
        }
        lastStatusKey = key;
        lastStatusAt = time;
        sendControl("st-" + hexEncode(id) + "-" +
                    Math.max(0, Math.floor(video.currentTime || 0)) + "-" +
                    (playing ? "1" : "0"));
    }

    // Al volver de HOME, la parte nativa deja en window.__wyldtubeInbox el
    // segundo en que iba el Mini.
    function applyInbox() {
        var inbox = window.__wyldtubeInbox;
        if (!inbox) {
            return;
        }
        window.__wyldtubeInbox = null;
        var resume = inbox.resume;
        if (resume && resume.open) {
            // YouTube se acaba de abrir y el Mini tenía un vídeo: abrirlo.
            pendingOpen = {
                id: resume.id, t: resume.t, playing: resume.playing,
                since: now(), lastTry: 0
            };
            logDiagnostic("el Mini tenía un vídeo: se abre en " + formatTime(resume.t));
            processPendingOpen();
            return;
        }
        var video = getVideo();
        if (!resume || !video || now() - resume.at > RESUME_MAX_AGE_MS) {
            return;
        }
        if (resume.id !== currentVideoId()) {
            logDiagnostic("el Mini tenía otro vídeo: no se continúa");
            return;
        }
        try {
            video.currentTime = resume.t;
            if (resume.playing) {
                var promise = video.play();
                if (promise && promise["catch"]) {
                    promise["catch"](function () {});
                }
            } else {
                video.pause();
            }
            logDiagnostic("sigue desde el Mini en " + formatTime(resume.t));
        } catch (error) {
            logDiagnostic("no se pudo continuar: " + error);
        }
    }

    var pendingOpen = null;
    var pipSeenActive = false;

    // Al abrir el minirreproductor de TizenTube (botón de la configuración
    // del vídeo), el vídeo pasa al Mini y, si está activado, YouTube se cierra.
    function checkPipToMini() {
        var active = isPipActive();
        if (active && !pipSeenActive && config.pipToMini && miniInstalled()) {
            if (handOffNow("botón minirreproductor")) {
                showNotice(config.closeOnHandoff ?
                    "Pasando a WyldTube Mini… YouTube se cerrará solo en cuanto suene." :
                    "Pasando a WyldTube Mini…");
            }
        }
        pipSeenActive = active;
    }

    // Abre (y reintenta abrir) el vídeo que tenía el Mini hasta que suena en
    // el segundo correcto.
    function processPendingOpen() {
        if (!pendingOpen) {
            return;
        }
        var time = now();
        if (time - pendingOpen.since > OPEN_GIVE_UP_MS) {
            logDiagnostic("no se pudo abrir el vídeo del Mini");
            pendingOpen = null;
            return;
        }
        var video = getVideo();
        if (video && currentVideoId() === pendingOpen.id) {
            try {
                if (Math.abs((video.currentTime || 0) - pendingOpen.t) > 3) {
                    video.currentTime = pendingOpen.t;
                }
                if (!pendingOpen.playing) {
                    video.pause();
                }
                logDiagnostic("sigue desde el Mini en " + formatTime(pendingOpen.t));
            } catch (error) {
                logDiagnostic("no se pudo continuar: " + error);
            }
            pendingOpen = null;
            return;
        }
        if (time - pendingOpen.lastTry < OPEN_RETRY_MS) {
            return;
        }
        pendingOpen.lastTry = time;
        try {
            resolveYouTubeCommand({
                watchEndpoint: {
                    videoId: pendingOpen.id,
                    startTimeSeconds: Math.floor(pendingOpen.t)
                }
            });
        } catch (error) {
            // YouTube aún no ha cargado: se reintenta en el siguiente tick.
        }
    }

    // Pasa el vídeo actual al Mini. Con closeOnHandoff, el Mini cierra
    // YouTube en cuanto empieza a sonar.
    function handOffNow(origin) {
        var video = getVideo();
        var id = video ? currentVideoId() : null;
        if (!id) {
            logDiagnostic("no hay vídeo para pasar al Mini");
            return false;
        }
        if (!miniInstalled()) {
            logDiagnostic("WyldTube Mini no está instalado");
            return false;
        }
        var seconds = Math.max(0, Math.floor(video.currentTime || 0));
        sendControl("mp-" + hexEncode(id) + "-" + seconds + "-" +
                    (config.closeOnHandoff ? "c" : "k"));
        logDiagnostic("pasado al Mini (" + origin + ") en " + formatTime(seconds));
        if (!video.paused) {
            video.pause();
        }
        return true;
    }

    var notice = null;
    var noticeTimer = null;

    function showNotice(text) {
        if (!notice) {
            notice = document.createElement("div");
            notice.style.position = "fixed";
            notice.style.left = "50%";
            notice.style.bottom = "8%";
            notice.style.transform = "translateX(-50%)";
            notice.style.zIndex = "2147483601";
            notice.style.padding = "16px 28px";
            notice.style.borderRadius = "14px";
            notice.style.backgroundColor = "rgba(15,15,15,0.95)";
            notice.style.color = "#f1f1f1";
            notice.style.fontSize = "22px";
            (document.body || document.documentElement).appendChild(notice);
        }
        notice.textContent = text;
        notice.style.display = "block";
        if (noticeTimer) {
            clearTimeout(noticeTimer);
        }
        noticeTimer = setTimeout(function () {
            notice.style.display = "none";
        }, 8000);
    }

    // ------------------------------------------------------------------
    // Registro en youtube_log.txt (se ve en «Diagnóstico» del overlay)
    // ------------------------------------------------------------------

    var nativeLogCount = 0;

    // La línea viaja como «lg-<n>-<hex>»: el número evita apuntarla dos
    // veces (la orden llega por XHR y por imagen). Solo ASCII y 28
    // caracteres, para no pasar del límite de 63 de un nombre de host.
    function logNative(text) {
        var clean = String(text).replace(/[^\x20-\x7e]/g, "?").slice(0, 28);
        nativeLogCount++;
        sendControl("lg-" + nativeLogCount + "-" + hexEncode(clean));
    }

    // ------------------------------------------------------------------
    // Entrada «WyldTube Mini» en el menú Configuración del vídeo
    // ------------------------------------------------------------------
    //
    // Se hace como TizenTube con su «Mini Player»: al abrir YouTube el menú
    // de ajustes del vídeo (openPopupAction), se añade una entrada más. Es
    // propia de WyldTube, así que aparece aunque el parche de TizenTube no
    // funcione con esta versión de YouTube.

    var MENU_ACTION = "WYLDTUBE_MINI";
    var MENU_TITLE = "WyldTube Mini (ventana flotante)";
    var menuPatchLogged = false;
    var popupsLogged = {};
    var popupsLoggedCount = 0;

    function popupItems(action) {
        try {
            var items = action.popup.overlaySectionRenderer.overlay.overlayTwoPanelRenderer
                .actionPanel.overlayPanelRenderer.content.overlayPanelItemListRenderer.items;
            return items && typeof items.splice === "function" ? items : null;
        } catch (error) {
            return null;
        }
    }

    function itemIcon(item) {
        var link = item && item.compactLinkRenderer;
        return link && link.icon ? link.icon.iconType : "";
    }

    function itemTitle(item) {
        var link = item && item.compactLinkRenderer;
        return link && link.title ? link.title.simpleText : "";
    }

    function isPlaybackSettings(action, items) {
        if (action.uniqueId === "playback-settings") {
            return true;
        }
        // Por si cambia el nombre: el menú de ajustes es el que tiene la
        // entrada de velocidad o la de calidad.
        for (var i = 0; i < items.length; i++) {
            var icon = itemIcon(items[i]);
            if (icon === "SLOW_MOTION_VIDEO" || icon === "SETTINGS_QUALITY" ||
                icon === "HD") {
                return true;
            }
        }
        return false;
    }

    function inspectPopup(action) {
        var id = String(action.uniqueId || "?");
        if (!popupsLogged[id] && popupsLoggedCount < 12) {
            popupsLogged[id] = true;
            popupsLoggedCount++;
            logNative("menu " + id);
        }
        var items = popupItems(action);
        if (!items || !isPlaybackSettings(action, items) || !miniInstalled()) {
            return;
        }
        for (var i = 0; i < items.length; i++) {
            if (itemTitle(items[i]) === MENU_TITLE) {
                return;
            }
        }
        items.splice(Math.min(2, items.length), 0, {
            compactLinkRenderer: {
                title: { simpleText: MENU_TITLE },
                subtitle: { simpleText: config.closeOnHandoff ?
                    "Sigue en flotante y cierra YouTube" :
                    "Sigue en flotante (YouTube abierto)" },
                icon: { iconType: "CLEAR_COOKIES" },
                serviceEndpoint: {
                    clickTrackingParams: "null",
                    signalAction: { signal: "POPUP_BACK", wyldtubeAction: MENU_ACTION }
                }
            }
        });
        logNative("menu: entrada anadida");
    }

    function isMenuCommand(command) {
        return !!(command && command.signalAction &&
                  command.signalAction.wyldtubeAction === MENU_ACTION);
    }

    function onMenuCommand(original, self, extra) {
        logNative("menu: pulsada");
        try {
            original.call(self, { signalAction: { signal: "POPUP_BACK" } }, extra);
        } catch (error) {
            // El menú se queda abierto; no importa.
        }
        setTimeout(function () {
            if (handOffNow("menú Configuración")) {
                showNotice(config.closeOnHandoff ?
                    "Pasando a WyldTube Mini… YouTube se cerrará cuando suene" :
                    "Pasando a WyldTube Mini…");
            } else {
                showNotice(miniInstalled() ? "No se encuentra el vídeo que suena" :
                    "WyldTube Mini no está instalado");
            }
        }, 0);
    }

    // Se comprueba en cada vuelta: _yttv aparece cuando YouTube termina de
    // cargar, y TizenTube puede envolver resolveCommand por encima (entonces
    // el suyo llama al nuestro, que sigue funcionando).
    function patchSettingsMenu() {
        var yttv = window._yttv;
        if (!yttv) {
            return;
        }
        for (var key in yttv) {
            var entry = yttv[key];
            var instance = entry && entry.instance;
            if (!instance || typeof instance.resolveCommand !== "function" ||
                instance.__wyldtubeMenuPatched) {
                continue;
            }
            var original = instance.resolveCommand;
            instance.resolveCommand = (function (original) {
                return function (command, extra) {
                    try {
                        if (isMenuCommand(command)) {
                            onMenuCommand(original, this, extra);
                            return true;
                        }
                        if (command && command.openPopupAction) {
                            inspectPopup(command.openPopupAction);
                        }
                    } catch (error) {
                        // Nunca romper la navegación de YouTube.
                    }
                    return original.apply(this, arguments);
                };
            })(original);
            instance.__wyldtubeMenuPatched = true;
            if (!menuPatchLogged) {
                menuPatchLogged = true;
                logNative("menu: parche puesto");
            }
        }
    }

    function syncWithNative(force) {
        var time = now();
        if (!force && time - lastSyncAt < SYNC_INTERVAL_MS) {
            return;
        }
        lastSyncAt = time;
        sendControl("sy");
        applyInbox();
    }

    function onLifecycleEvent(event) {
        var target = event.target;
        // Los blur/focus de elementos también llegan en fase de captura; solo
        // interesan los de la ventana o el documento.
        if (target !== window && target !== document) {
            return;
        }
        var hidden = document.hidden === true;
        logDiagnostic(event.type + (event.type === "visibilitychange" ?
            (hidden ? " (oculta)" : " (visible)") : ""));
        if (event.type === "visibilitychange" || event.type === "webkitvisibilitychange") {
            var video = getVideo();
            if (hidden && config.handoffOnHome && miniInstalled() &&
                video && !video.paused) {
                // Se avisa desde aquí además de desde el aviso de foco nativo:
                // basta con que llegue uno. Después YouTube se pausa para no
                // sonar a la vez que el Mini.
                handOffNow("HOME");
                if (!video.paused) {
                    video.pause();
                }
            } else if (!hidden) {
                sendControl("tb");
                syncWithNative(true);
                setTimeout(function () { syncWithNative(true); }, 700);
                setTimeout(function () { syncWithNative(true); }, 2000);
            }
        }
    }

    function onMediaEvent(event) {
        var video = event.target;
        if (!video || video.tagName !== "VIDEO") {
            return;
        }
        if (event.type === "pause") {
            logDiagnostic("pausa en " + formatTime(video.currentTime));
        } else if (event.type === "play") {
            logDiagnostic("play");
        }
        reportStatus(true);
    }

    function setCloseOnHandoff(enabled) {
        config.closeOnHandoff = enabled;
        saveConfig();
        sendControl(enabled ? "cy-1" : "cy-0");
    }

    function setHandoff(enabled) {
        config.handoffOnHome = enabled;
        saveConfig();
        sendControl(enabled ? "ho-1" : "ho-0");
        logDiagnostic("relevo al Mini " + (enabled ? "activado" : "desactivado"));
    }

    // ------------------------------------------------------------------
    // Ventana flotante
    // ------------------------------------------------------------------

    var frame = null;
    var frameLabel = null;
    var moveMode = false;
    var lastAppliedGeometry = "";
    var pipWasActive = false;

    function windowSize() {
        var view = viewport();
        var width = SIZES[config.sizeIndex] * view.width;
        var height = width * 9 / 16;
        return {
            widthFraction: width / view.width,
            heightFraction: height / view.height
        };
    }

    function defaultPosition() {
        var size = windowSize();
        return {
            x: 1 - size.widthFraction - EDGE_MARGIN,
            y: 1 - size.heightFraction - EDGE_MARGIN * 2
        };
    }

    function currentPosition() {
        if (typeof config.x !== "number" || typeof config.y !== "number") {
            return defaultPosition();
        }
        return clampPosition(config.x, config.y);
    }

    function clampPosition(x, y) {
        var size = windowSize();
        return {
            x: clamp(x, 0, Math.max(0, 1 - size.widthFraction)),
            y: clamp(y, 0, Math.max(0, 1 - size.heightFraction))
        };
    }

    function snapPosition(position) {
        if (!config.snapToEdges) {
            return position;
        }
        var size = windowSize();
        var x = position.x;
        var y = position.y;
        var right = 1 - size.widthFraction - EDGE_MARGIN;
        var bottom = 1 - size.heightFraction - EDGE_MARGIN;
        if (Math.abs(x - EDGE_MARGIN) < SNAP_DISTANCE) {
            x = EDGE_MARGIN;
        } else if (Math.abs(x - right) < SNAP_DISTANCE) {
            x = right;
        }
        if (Math.abs(y - EDGE_MARGIN) < SNAP_DISTANCE) {
            y = EDGE_MARGIN;
        } else if (Math.abs(y - bottom) < SNAP_DISTANCE) {
            y = bottom;
        }
        return clampPosition(x, y);
    }

    function geometryPixels() {
        var view = viewport();
        var size = windowSize();
        var position = currentPosition();
        return {
            left: Math.round(position.x * view.width),
            top: Math.round(position.y * view.height),
            width: Math.round(size.widthFraction * view.width),
            height: Math.round(size.heightFraction * view.height)
        };
    }

    function ensureFrame() {
        if (frame) {
            return frame;
        }
        frame = document.createElement("div");
        frame.id = "wyldtube-frame";
        frame.style.position = "fixed";
        frame.style.zIndex = "2147483000";
        frame.style.boxSizing = "border-box";
        frame.style.borderRadius = "10px";
        frame.style.backgroundColor = "rgba(0,0,0,0)";
        frame.style.display = "none";

        frameLabel = document.createElement("div");
        frameLabel.style.position = "absolute";
        frameLabel.style.left = "0";
        frameLabel.style.right = "0";
        frameLabel.style.bottom = "0";
        frameLabel.style.padding = "6px 10px";
        frameLabel.style.backgroundColor = "rgba(0,0,0,0.72)";
        frameLabel.style.color = "#fff";
        frameLabel.style.fontSize = "16px";
        frameLabel.style.lineHeight = "20px";
        frameLabel.style.display = "none";
        frameLabel.style.borderBottomLeftRadius = "8px";
        frameLabel.style.borderBottomRightRadius = "8px";
        frame.appendChild(frameLabel);

        installTouchDrag(frame);
        (document.body || document.documentElement).appendChild(frame);
        return frame;
    }

    function styleFrame() {
        if (!frame) {
            return;
        }
        if (moveMode) {
            frame.style.border = "4px solid #3ea6ff";
            frame.style.boxShadow = "0 0 24px rgba(62,166,255,0.8)";
            frameLabel.style.display = "block";
            frameLabel.textContent = "Cruceta: mover · L/R: tamaño (" +
                SIZE_NAMES[config.sizeIndex] + ") · A: ver en grande · " +
                "B: guardar";
        } else {
            frame.style.border = config.showFrame ?
                "3px solid rgba(255,255,255,0.85)" : "0 solid transparent";
            frame.style.boxShadow = config.showFrame ?
                "0 6px 20px rgba(0,0,0,0.6)" : "none";
            frameLabel.style.display = "none";
        }
    }

    function applyGeometry(force) {
        var video = getVideo();
        var active = isPipActive() && !!video;

        if (!active) {
            if (pipWasActive) {
                pipWasActive = false;
                lastAppliedGeometry = "";
                restoreCaptions();
                setMoveMode(false);
                if (frame) {
                    frame.style.display = "none";
                }
            }
            return;
        }

        if (!pipWasActive) {
            pipWasActive = true;
            logDiagnostic("ventana flotante abierta");
        }

        hideCaptions(video);

        var g = geometryPixels();
        var key = g.left + "," + g.top + "," + g.width + "," + g.height;
        var videoMoved = video.style.left !== g.left + "px" ||
            video.style.top !== g.top + "px" ||
            video.style.width !== g.width + "px" ||
            video.style.height !== g.height + "px";

        if (!force && key === lastAppliedGeometry && !videoMoved) {
            return;
        }
        lastAppliedGeometry = key;

        try {
            video.style.removeProperty("inset");
        } catch (error) {
            // Cobalt antiguo: sin removeProperty.
        }
        video.style.left = g.left + "px";
        video.style.top = g.top + "px";
        video.style.width = g.width + "px";
        video.style.height = g.height + "px";

        ensureFrame();
        frame.style.left = g.left + "px";
        frame.style.top = g.top + "px";
        frame.style.width = g.width + "px";
        frame.style.height = g.height + "px";
        frame.style.display = "block";
        styleFrame();
    }

    // --- Volver a pantalla completa (como pipToFullscreen de TizenTube) ---

    function looksLikePlayerService(service) {
        return !!(service && typeof service === "object" &&
                  ("loadedPlaybackConfig" in service ||
                   typeof service.loadVideo === "function"));
    }

    // Igual que TizenTube: la entrada de _yttv que tiene «mappings» es el
    // contenedor de servicios, y el servicio se pide con entry.get(nombre).
    // entry.mappings.get(nombre) solo devuelve la receta del servicio, no el
    // servicio, así que se usa únicamente si de verdad parece el servicio.
    function findPlayerService() {
        var yttv = window._yttv;
        if (!yttv) {
            return null;
        }
        for (var key in yttv) {
            var entry = yttv[key];
            if (!entry || !entry.mappings) {
                continue;
            }
            var service = null;
            try {
                if (typeof entry.get === "function") {
                    service = entry.get("PlayerService");
                }
                if (!looksLikePlayerService(service) &&
                    typeof entry.mappings.get === "function") {
                    service = entry.mappings.get("PlayerService");
                }
            } catch (error) {
                service = null;
            }
            if (looksLikePlayerService(service)) {
                return service;
            }
        }
        return null;
    }

    // Respaldo: en YouTube para TV la dirección es …/tv#/watch?v=<id>&…
    function videoIdFromLocation() {
        var hash = String((window.location && window.location.hash) || "");
        if (hash.indexOf("/watch") < 0) {
            return null;
        }
        var match = /[?&]v=([A-Za-z0-9_-]{11})(?:&|$)/.exec(hash);
        return match ? match[1] : null;
    }

    function resolveYouTubeCommand(command) {
        var yttv = window._yttv;
        for (var key in yttv) {
            var entry = yttv[key];
            if (entry && entry.instance &&
                typeof entry.instance.resolveCommand === "function") {
                return entry.instance.resolveCommand(command);
            }
        }
        throw new Error("resolveCommand no encontrado");
    }

    function returnToFullscreen() {
        var video = getVideo();
        var service = findPlayerService();
        var playback = service && service.loadedPlaybackConfig;
        if (!video || !playback || !playback.watchEndpoint) {
            logDiagnostic("no se pudo volver a pantalla completa");
            return false;
        }
        moveMode = false;
        styleFrame();
        try {
            playback.watchEndpoint.startTimeSeconds = Math.floor(video.currentTime);
            resolveYouTubeCommand({
                clickTrackingParams: playback.clickTrackingParams,
                commandMetadata: playback.commandMetadata,
                watchEndpoint: playback.watchEndpoint
            });
            window.isPipPlaying = false;
            logDiagnostic("vuelta a pantalla completa");
            applyGeometry(false);
            return true;
        } catch (error) {
            logDiagnostic("error al volver a pantalla completa: " + error);
            return false;
        }
    }

    // --- Subtítulos ocultos durante la ventana flotante ---

    var hiddenCaptions = [];
    var reportedCaptionClasses = false;

    function classText(node) {
        var value = node.className;
        if (typeof value !== "string") {
            value = node.getAttribute ? node.getAttribute("class") || "" : "";
        }
        return value;
    }

    function hideCaptionNode(node, video) {
        // Nunca ocultar un contenedor que tenga dentro el propio vídeo.
        if (!node || !node.style || node.style.display === "none" ||
            node === video || (video && node.contains && node.contains(video))) {
            return;
        }
        hiddenCaptions.push({ node: node, display: node.style.display });
        node.style.display = "none";
        if (!reportedCaptionClasses) {
            reportedCaptionClasses = true;
            logDiagnostic("subtítulos ocultos: " + node.tagName.toLowerCase() +
                          "." + classText(node).split(" ").slice(0, 2).join("."));
        }
    }

    function hideCaptions(video) {
        var roots = document.querySelectorAll(PLAYER_ROOT_SELECTORS);
        for (var i = 0; i < roots.length; i++) {
            var nodes = roots[i].getElementsByTagName("*");
            for (var j = 0; j < nodes.length; j++) {
                var node = nodes[j];
                if (CAPTION_PATTERN.test(classText(node)) ||
                    CAPTION_PATTERN.test(node.tagName)) {
                    hideCaptionNode(node, video);
                }
            }
        }
        var known = document.querySelectorAll(KNOWN_CAPTION_SELECTORS);
        for (var k = 0; k < known.length; k++) {
            hideCaptionNode(known[k], video);
        }
    }

    function restoreCaptions() {
        for (var i = 0; i < hiddenCaptions.length; i++) {
            hiddenCaptions[i].node.style.display = hiddenCaptions[i].display;
        }
        hiddenCaptions = [];
        reportedCaptionClasses = false;
    }

    function setPosition(x, y, snap) {
        var position = clampPosition(x, y);
        if (snap) {
            position = snapPosition(position);
        }
        config.x = position.x;
        config.y = position.y;
        applyGeometry(true);
    }

    function moveBy(dx, dy) {
        var position = currentPosition();
        setPosition(position.x + dx * MOVE_STEP, position.y + dy * MOVE_STEP, false);
    }

    function resizeBy(delta) {
        var oldSize = windowSize();
        var position = currentPosition();
        var centerX = position.x + oldSize.widthFraction / 2;
        var centerY = position.y + oldSize.heightFraction / 2;
        config.sizeIndex = clamp(config.sizeIndex + delta, 0, SIZES.length - 1);
        var newSize = windowSize();
        // Cambiar de tamaño manteniendo el centro de la ventana.
        setPosition(centerX - newSize.widthFraction / 2,
                    centerY - newSize.heightFraction / 2, false);
        styleFrame();
        saveConfig();
    }

    function resetWindow() {
        config.x = null;
        config.y = null;
        config.sizeIndex = DEFAULT_CONFIG.sizeIndex;
        saveConfig();
        applyGeometry(true);
    }

    function setMoveMode(enabled) {
        if (moveMode === enabled) {
            return;
        }
        moveMode = enabled;
        if (!enabled) {
            var snapped = snapPosition(currentPosition());
            config.x = snapped.x;
            config.y = snapped.y;
            saveConfig();
            applyGeometry(true);
        }
        styleFrame();
        logDiagnostic(enabled ? "modo mover" : "posición guardada");
    }

    // Arrastre táctil (modo portátil). Usa Pointer Events si existen y, si
    // no, Touch Events.
    function installTouchDrag(element) {
        var dragging = false;
        var startX = 0;
        var startY = 0;
        var originX = 0;
        var originY = 0;
        var moved = false;
        var startedAt = 0;

        function begin(clientX, clientY) {
            var position = currentPosition();
            dragging = true;
            moved = false;
            startedAt = now();
            startX = clientX;
            startY = clientY;
            originX = position.x;
            originY = position.y;
        }

        function update(clientX, clientY) {
            if (!dragging) {
                return;
            }
            var view = viewport();
            var dx = (clientX - startX) / view.width;
            var dy = (clientY - startY) / view.height;
            if (Math.abs(dx) + Math.abs(dy) > 0.005) {
                moved = true;
            }
            setPosition(originX + dx, originY + dy, false);
        }

        function end() {
            if (!dragging) {
                return;
            }
            dragging = false;
            if (moved) {
                var snapped = snapPosition(currentPosition());
                setPosition(snapped.x, snapped.y, false);
                saveConfig();
                logDiagnostic("ventana arrastrada");
            } else if (now() - startedAt <= TAP_MAX_MS) {
                returnToFullscreen();
            }
        }

        if (window.PointerEvent) {
            element.addEventListener("pointerdown", function (event) {
                begin(event.clientX, event.clientY);
                swallow(event);
            });
            window.addEventListener("pointermove", function (event) {
                if (dragging) {
                    update(event.clientX, event.clientY);
                    swallow(event);
                }
            }, true);
            window.addEventListener("pointerup", end, true);
            window.addEventListener("pointercancel", end, true);
        } else {
            element.addEventListener("touchstart", function (event) {
                var touch = event.touches && event.touches[0];
                if (touch) {
                    begin(touch.clientX, touch.clientY);
                    swallow(event);
                }
            });
            window.addEventListener("touchmove", function (event) {
                var touch = event.touches && event.touches[0];
                if (dragging && touch) {
                    update(touch.clientX, touch.clientY);
                    swallow(event);
                }
            }, true);
            window.addEventListener("touchend", end, true);
            window.addEventListener("touchcancel", end, true);
        }
    }

    // ------------------------------------------------------------------
    // Panel de ajustes y diagnóstico
    // ------------------------------------------------------------------

    function panelItems() {
        var hasVideo = !!(getVideo() && currentVideoId());
        return [
            {
                label: config.closeOnHandoff ?
                    "Pasar al minirreproductor y cerrar YouTube" :
                    "Pasar al minirreproductor",
                value: !miniInstalled() ? "Mini no instalado" :
                    (hasVideo ? "Pulsa A" : "Pon antes un vídeo"),
                action: function () {
                    if (!hasVideo || !miniInstalled()) {
                        return;
                    }
                    closePanel();
                    if (handOffNow("panel")) {
                        showNotice(config.closeOnHandoff ?
                            "Pasando a WyldTube Mini… YouTube se cerrará solo en cuanto suene." :
                            "Pasando a WyldTube Mini…");
                    }
                }
            },
            {
                label: "Cerrar YouTube al pasar al Mini",
                value: config.closeOnHandoff ? "Sí" : "No",
                action: function () {
                    setCloseOnHandoff(!config.closeOnHandoff);
                }
            },
            {
                label: "Botón minirreproductor de YouTube → pasar al Mini",
                value: config.pipToMini ? "Sí" : "No",
                action: function () {
                    config.pipToMini = !config.pipToMini;
                    saveConfig();
                }
            },
            {
                label: "Seguir en WyldTube Mini al pulsar HOME",
                value: (config.handoffOnHome ? "Sí" : "No") +
                    (miniInstalled() ? "" : " (Mini no instalado)"),
                action: function () {
                    setHandoff(!config.handoffOnHome);
                }
            },
            {
                label: "Tamaño de la ventana flotante",
                value: SIZE_NAMES[config.sizeIndex],
                action: function () {
                    config.sizeIndex = (config.sizeIndex + 1) % SIZES.length;
                    saveConfig();
                    applyGeometry(true);
                }
            },
            {
                label: "Mover la ventana flotante",
                value: isPipActive() ? "Pulsa A" : "Abre antes el minirreproductor",
                action: function () {
                    if (isPipActive()) {
                        closePanel();
                        setMoveMode(true);
                    }
                }
            },
            {
                label: "Ver la ventana flotante en grande",
                value: isPipActive() ? "Pulsa A" : "",
                action: function () {
                    if (isPipActive()) {
                        closePanel();
                        returnToFullscreen();
                    }
                }
            },
            {
                label: "Marco alrededor de la ventana",
                value: config.showFrame ? "Sí" : "No",
                action: function () {
                    config.showFrame = !config.showFrame;
                    saveConfig();
                    styleFrame();
                }
            },
            {
                label: "Imán a los bordes",
                value: config.snapToEdges ? "Sí" : "No",
                action: function () {
                    config.snapToEdges = !config.snapToEdges;
                    saveConfig();
                }
            },
            {
                label: "Botón de atajo",
                value: panel.learningHotkey ? "Pulsa el botón que quieras…" :
                    config.hotkeys.map(keyName).join(", "),
                action: function () {
                    panel.learningHotkey = true;
                    renderPanel();
                }
            },
            {
                label: "Restablecer posición y tamaño",
                value: "",
                action: resetWindow
            },
            {
                label: "Cerrar",
                value: "",
                action: closePanel
            }
        ];
    }

    function ensurePanel() {
        if (panel.element) {
            return panel.element;
        }
        var element = document.createElement("div");
        element.id = "wyldtube-panel";
        element.style.position = "fixed";
        element.style.left = "4%";
        element.style.top = "8%";
        element.style.width = "46%";
        element.style.maxHeight = "84%";
        element.style.overflow = "hidden";
        element.style.zIndex = "2147483600";
        element.style.padding = "24px 28px";
        element.style.borderRadius = "16px";
        element.style.backgroundColor = "rgba(15,15,15,0.95)";
        element.style.color = "#f1f1f1";
        element.style.fontSize = "20px";
        element.style.lineHeight = "28px";
        element.style.boxShadow = "0 12px 40px rgba(0,0,0,0.7)";
        element.style.display = "none";
        (document.body || document.documentElement).appendChild(element);
        panel.element = element;
        return element;
    }

    function textBlock(tag, text, styles) {
        var element = document.createElement(tag);
        element.textContent = text;
        for (var key in styles) {
            if (Object.prototype.hasOwnProperty.call(styles, key)) {
                element.style[key] = styles[key];
            }
        }
        return element;
    }

    function renderPanel() {
        var element = ensurePanel();
        while (element.firstChild) {
            element.removeChild(element.firstChild);
        }

        element.appendChild(textBlock("div", "WyldTube " + VERSION, {
            fontSize: "28px", fontWeight: "bold", marginBottom: "4px"
        }));
        element.appendChild(textBlock("div", nativeStatusText(), {
            fontSize: "15px", color: "#aaaaaa", marginBottom: "4px"
        }));
        element.appendChild(textBlock("div", channelStatusText(), {
            fontSize: "15px", color: window.__wyldtubePong ? "#aaaaaa" : "#ff8a80",
            marginBottom: "14px"
        }));

        var items = panelItems();
        panel.selected = clamp(panel.selected, 0, items.length - 1);
        for (var i = 0; i < items.length; i++) {
            var row = document.createElement("div");
            row.style.padding = "8px 14px";
            row.style.borderRadius = "10px";
            row.style.marginBottom = "4px";
            if (i === panel.selected) {
                row.style.backgroundColor = "#f1f1f1";
                row.style.color = "#0f0f0f";
            }
            row.appendChild(textBlock("span", items[i].label, {}));
            if (items[i].value) {
                row.appendChild(textBlock("span", "  —  " + items[i].value, {
                    fontWeight: "bold"
                }));
            }
            element.appendChild(row);
        }

        element.appendChild(textBlock("div",
            "Cruceta: elegir · A: cambiar · B: cerrar", {
                fontSize: "15px", color: "#aaaaaa", marginTop: "12px"
            }));
        element.appendChild(textBlock("div",
            "Últimas teclas: " + (recentKeys.length ? recentKeys.join(" ") : "—"), {
                fontSize: "15px", color: "#aaaaaa"
            }));
        element.appendChild(textBlock("div", "Diagnóstico:", {
            fontSize: "15px", color: "#aaaaaa", marginTop: "6px"
        }));
        for (var j = 0; j < diagnostics.length; j++) {
            element.appendChild(textBlock("div", diagnostics[j], {
                fontSize: "14px", lineHeight: "19px", color: "#8f8f8f"
            }));
        }
    }

    function openPanel() {
        panel.open = true;
        panel.learningHotkey = false;
        setMoveMode(false);
        ensurePanel().style.display = "block";
        pingNative();
        renderPanel();
        // La respuesta puede llegar un poco después (por la vía de imagen).
        setTimeout(function () {
            if (panel.open) {
                renderPanel();
            }
        }, 800);
    }

    function closePanel() {
        panel.open = false;
        panel.learningHotkey = false;
        if (panel.element) {
            panel.element.style.display = "none";
        }
    }

    // ------------------------------------------------------------------
    // Teclado / mando
    // ------------------------------------------------------------------

    var sequence = [];

    function rememberKey(code) {
        recentKeys.push(keyName(code));
        if (recentKeys.length > 8) {
            recentKeys.shift();
        }
    }

    function trackPanelSequence(code) {
        var time = now();
        sequence.push({ code: code, time: time });
        while (sequence.length > PANEL_SEQUENCE.length) {
            sequence.shift();
        }
        if (sequence.length !== PANEL_SEQUENCE.length ||
            time - sequence[0].time > PANEL_SEQUENCE_WINDOW_MS) {
            return false;
        }
        for (var i = 0; i < PANEL_SEQUENCE.length; i++) {
            if (sequence[i].code !== PANEL_SEQUENCE[i]) {
                return false;
            }
        }
        sequence = [];
        return true;
    }

    function handlePanelKey(event, code) {
        if (panel.learningHotkey) {
            if (!DIRECTION[code] && !contains(CONFIRM_KEYS, code) &&
                !contains(BACK_KEYS, code)) {
                config.hotkeys = [code];
                saveConfig();
                logDiagnostic("atajo asignado: " + keyName(code));
            }
            panel.learningHotkey = false;
            renderPanel();
            swallow(event);
            return;
        }

        var items = panelItems();
        var direction = DIRECTION[code];
        if (direction && direction[1] !== 0) {
            panel.selected = (panel.selected + direction[1] + items.length) % items.length;
            renderPanel();
        } else if (contains(CONFIRM_KEYS, code)) {
            items[panel.selected].action();
            if (panel.open) {
                renderPanel();
            }
        } else if (contains(BACK_KEYS, code) || contains(config.hotkeys, code)) {
            closePanel();
        }
        swallow(event);
    }

    function handleMoveKey(event, code) {
        var direction = DIRECTION[code];
        if (direction) {
            moveBy(direction[0], direction[1]);
        } else if (contains(GROW_KEYS, code)) {
            resizeBy(1);
        } else if (contains(SHRINK_KEYS, code)) {
            resizeBy(-1);
        } else if (contains(CONFIRM_KEYS, code)) {
            setMoveMode(false);
            returnToFullscreen();
        } else if (contains(BACK_KEYS, code) || contains(config.hotkeys, code)) {
            setMoveMode(false);
        }
        swallow(event);
    }

    function onKeyDown(event) {
        var code = event.keyCode || event.which || 0;
        rememberKey(code);

        if (panel.open) {
            handlePanelKey(event, code);
            return;
        }

        if (moveMode) {
            if (!isPipActive()) {
                setMoveMode(false);
                return;
            }
            handleMoveKey(event, code);
            return;
        }

        if (contains(config.hotkeys, code)) {
            // Con el minirreproductor abierto, el atajo mueve la ventana;
            // si no, abre el panel.
            if (isPipActive()) {
                setMoveMode(true);
            } else {
                openPanel();
            }
            swallow(event);
            return;
        }

        if (trackPanelSequence(code)) {
            openPanel();
            swallow(event);
        }
    }

    function onKeyUp(event) {
        if (panel.open || moveMode) {
            swallow(event);
        }
    }

    // ------------------------------------------------------------------
    // Arranque
    // ------------------------------------------------------------------

    var config = loadConfig();

    // En fase de captura, window recibe también los eventos del documento:
    // basta con escuchar una vez.
    for (var i = 0; i < LIFECYCLE_EVENTS.length; i++) {
        window.addEventListener(LIFECYCLE_EVENTS[i], onLifecycleEvent, true);
    }
    // Los eventos de <video> no burbujean: escuchar en captura.
    document.addEventListener("pause", onMediaEvent, true);
    document.addEventListener("play", onMediaEvent, true);
    document.addEventListener("seeked", onMediaEvent, true);
    window.addEventListener("keydown", onKeyDown, true);
    window.addEventListener("keyup", onKeyUp, true);
    window.addEventListener("resize", function () {
        applyGeometry(true);
    });

    // Detector de congelación: si entre dos ticks pasan más de 2 s, el
    // sistema tuvo la app parada. Comparar con lo que avanzó el vídeo dice si
    // el proceso siguió vivo (y solo se cortó el audio) o se suspendió.
    var lastTickAt = now();
    var lastTickVideoTime = null;

    function checkFreeze() {
        var time = now();
        var video = getVideo();
        var videoTime = video ? video.currentTime : null;
        var gap = time - lastTickAt;
        if (gap > FREEZE_THRESHOLD_MS) {
            var message = "app congelada " + Math.round(gap / 1000) + " s";
            if (videoTime !== null && lastTickVideoTime !== null) {
                message += " · vídeo avanzó " +
                    Math.round(videoTime - lastTickVideoTime) + " s";
            }
            logDiagnostic(message);
        }
        lastTickAt = time;
        lastTickVideoTime = videoTime;
    }

    setInterval(function () {
        checkFreeze();
        applyGeometry(false);
        reportStatus(false);
        if (document.hidden !== true) {
            syncWithNative(false);
        }
        processPendingOpen();
        checkPipToMini();
        patchSettingsMenu();
    }, TICK_MS);

    // ------------------------------------------------------------------
    // Sonda de red (diagnóstico)
    // ------------------------------------------------------------------
    //
    // Apunta en youtube_log.txt, en pocas líneas, cómo pide esta versión de
    // YouTube el audio y el vídeo (GET con enlace normal o SABR por POST) y qué
    // le devuelve /youtubei/v1/player. Solo mira: no cambia ninguna petición.

    var probeLines = 0;
    var PROBE_MAX_LINES = 16;
    var probeSeen = {};

    function probeLog(text) {
        if (probeLines >= PROBE_MAX_LINES || probeSeen[text]) {
            return;
        }
        probeSeen[text] = true;
        probeLines++;
        logNative(text);
    }

    function urlParam(url, name) {
        var match = new RegExp("[?&]" + name + "=([^&]*)").exec(url);
        return match ? decodeURIComponent(match[1]) : null;
    }

    function probeMedia(url, method, via) {
        var flags = (urlParam(url, "sabr") === "1" ? "s" : "") +
            (urlParam(url, "range") !== null ? "r" : "") +
            (urlParam(url, "pot") !== null ? "p" : "") +
            (urlParam(url, "n") !== null ? "n" : "") +
            (urlParam(url, "sig") !== null || urlParam(url, "lsig") !== null ? "g" : "");
        var itag = urlParam(url, "itag") || "-";
        var client = (urlParam(url, "c") || "-").slice(0, 9);
        probeLog("gv " + via + method.charAt(0) + " i" + itag + " " + client + " " +
                 (flags || "0"));
    }

    function probePlayerResponse(text) {
        try {
            var data = JSON.parse(text);
            var streaming = data.streamingData || {};
            var formats = streaming.adaptiveFormats || [];
            var plain = 0;
            var ciphered = 0;
            for (var i = 0; i < formats.length; i++) {
                if (formats[i].url) {
                    plain++;
                } else if (formats[i].signatureCipher || formats[i].cipher) {
                    ciphered++;
                }
            }
            var status = (data.playabilityStatus && data.playabilityStatus.status) || "?";
            probeLog("pl " + status.slice(0, 6) + " u" + plain + " c" + ciphered +
                     (streaming.serverAbrStreamingUrl ? " sabr" : "") +
                     (streaming.hlsManifestUrl ? " hls" : ""));
        } catch (error) {
            probeLog("pl ilegible " + String(text.length));
        }
    }

    function probeUrl(url, method, via) {
        url = String(url);
        if (url.indexOf(".wyldtube.invalid") >= 0) {
            return false;
        }
        if (url.indexOf("videoplayback") >= 0 || url.indexOf("googlevideo") >= 0) {
            probeMedia(url, method || "GET", via);
        }
        return url.indexOf("/youtubei/v1/player") >= 0;
    }

    function installNetworkProbe() {
        try {
            var proto = window.XMLHttpRequest && window.XMLHttpRequest.prototype;
            if (proto && !proto.__wyldtubeProbe) {
                proto.__wyldtubeProbe = true;
                var originalOpen = proto.open;
                proto.open = function (method, url) {
                    try {
                        if (probeUrl(url, method, "x")) {
                            var request = this;
                            request.addEventListener("load", function () {
                                try {
                                    if (request.responseType === "" ||
                                        request.responseType === "text") {
                                        probePlayerResponse(request.responseText);
                                    } else {
                                        probeLog("pl tipo " + request.responseType);
                                    }
                                } catch (error) {
                                    // Solo diagnóstico.
                                }
                            });
                        }
                    } catch (error) {
                        // Solo diagnóstico.
                    }
                    return originalOpen.apply(this, arguments);
                };
            }
        } catch (error) {
            probeLog("sonda xhr fallo");
        }
        try {
            if (typeof window.fetch === "function" && !window.fetch.__wyldtubeProbe) {
                var originalFetch = window.fetch;
                var wrapped = function (input, init) {
                    var promise = originalFetch.apply(this, arguments);
                    try {
                        var url = typeof input === "string" ? input : (input && input.url);
                        var method = (init && init.method) || (input && input.method) || "GET";
                        if (url && probeUrl(url, method, "f") && promise && promise.then) {
                            promise.then(function (response) {
                                try {
                                    response.clone().text().then(probePlayerResponse,
                                                                 function () {});
                                } catch (error) {
                                    // Solo diagnóstico.
                                }
                            }, function () {});
                        }
                    } catch (error) {
                        // Solo diagnóstico.
                    }
                    return promise;
                };
                wrapped.__wyldtubeProbe = true;
                window.fetch = wrapped;
            }
        } catch (error) {
            probeLog("sonda fetch fallo");
        }
    }

    installNetworkProbe();

    // Sincronizar los ajustes guardados con la parte nativa al arrancar, y
    // pedirle el vídeo que tuviera el Mini.
    sendControl(config.handoffOnHome ? "ho-1" : "ho-0");
    sendControl(config.closeOnHandoff ? "cy-1" : "cy-0");
    sendControl("rs");
    logDiagnostic("WyldTube " + VERSION + " cargado");
    logNative("js " + VERSION + " tizentube " +
              (typeof window.isPipPlaying === "boolean" ? "si" : "no"));
    patchSettingsMenu();

    // Acceso para depuración desde la consola remota de Cobalt.
    window.wyldtube = {
        version: VERSION,
        config: config,
        openPanel: openPanel,
        closePanel: closePanel,
        setMoveMode: setMoveMode,
        setHandoff: setHandoff,
        setCloseOnHandoff: setCloseOnHandoff,
        handOffNow: handOffNow,
        pingNative: pingNative,
        reportStatus: reportStatus,
        resetWindow: resetWindow,
        returnToFullscreen: returnToFullscreen,
        diagnostics: diagnostics
    };
})();
