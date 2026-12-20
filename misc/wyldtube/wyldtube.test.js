// Pruebas de assets/wyldtube.js en jsdom. Uso: npm install && npm test (en misc/wyldtube)
const fs = require("fs");
const assert = require("assert");
const { JSDOM } = require("jsdom");

const source = fs.readFileSync(process.argv[2], "utf8");
let failures = 0;
const pending = [];
function test(name, fn) {
    const fail = (e) => { failures++; console.log("FALLO " + name + "\n      " + e.message); };
    try {
        const result = fn();
        if (result && typeof result.then === "function") {
            pending.push(result.then(() => console.log("OK   " + name), fail));
        } else {
            console.log("OK   " + name);
        }
    } catch (e) { fail(e); }
}

function boot(stored, protoXhr) {
    const dom = new JSDOM('<!DOCTYPE html><body><video></video></body>', {
        runScripts: "outside-only", pretendToBeVisual: true, url: "https://www.youtube.com/tv"
    });
    const w = dom.window;
    Object.defineProperty(w, "innerWidth", { value: 1920, configurable: true });
    Object.defineProperty(w, "innerHeight", { value: 1080, configurable: true });
    if (stored) w.localStorage.setItem("wyldtube.config.v1", stored);
    w.__xhr = [];
    w.__lg = [];
    const record = (u) => {
        const lg = /^https:\/\/lg-\d+-([0-9a-f]*)\.wyldtube\.invalid\/$/.exec(u);
        if (lg) w.__lg.push(Buffer.from(lg[1], "hex").toString()); else w.__xhr.push(u);
    };
    if (protoXhr) {
        // Como en un navegador: open en el prototipo, con eventos.
        w.XMLHttpRequest = function () { this.listeners = {}; this.responseType = ""; };
        w.XMLHttpRequest.prototype.open = function (m, u) { record(u); };
        w.XMLHttpRequest.prototype.send = function () {};
        w.XMLHttpRequest.prototype.addEventListener = function (t, f) { this.listeners[t] = f; };
        w.__fetched = [];
        w.fetch = (input, init) => {
            w.__fetched.push(input);
            const body = w.__fetchBody || "{}";
            return Promise.resolve({ clone: () => ({ text: () => Promise.resolve(body) }) });
        };
    } else {
        w.XMLHttpRequest = function () {
            this.open = (m, u) => record(u);
            this.send = () => {};
        };
    }
    w.__intervals = [];
    w.setInterval = (fn) => { w.__intervals.push(fn); return 1; };
    w.isPipPlaying = false;
    w.eval(source);
    return w;
}
function tick(w) { w.__intervals.forEach(f => f()); }
function key(w, code, type = "keydown") {
    const ev = new w.Event(type, { bubbles: true, cancelable: true });
    ev.keyCode = code;
    const notCancelled = w.document.body.dispatchEvent(ev);
    return !notCancelled; // true si WyldTube se la tragó
}

test("arranca, avisa a la parte nativa (ho-1, cy-1) y pide el vídeo del Mini", () => {
    const w = boot();
    assert.ok(w.wyldtube);
    assert.deepStrictEqual(w.__xhr, ["https://ho-1.wyldtube.invalid/",
        "https://cy-1.wyldtube.invalid/", "https://rs.wyldtube.invalid/"]);
});

test("respeta la config guardada (segundo plano desactivado)", () => {
    const w = boot(JSON.stringify({ handoffOnHome: false, closeOnHandoff: false, sizeIndex: 3 }));
    assert.deepStrictEqual(w.__xhr, ["https://ho-0.wyldtube.invalid/",
        "https://cy-0.wyldtube.invalid/", "https://rs.wyldtube.invalid/"]);
    assert.strictEqual(w.wyldtube.config.sizeIndex, 3);
});

test("config corrupta no rompe el arranque", () => {
    const w = boot("{no es json");
    assert.ok(w.wyldtube);
    assert.strictEqual(w.wyldtube.config.handoffOnHome, true);
});

test("la ventana flotante se coloca abajo a la derecha por defecto", () => {
    const w = boot();
    w.isPipPlaying = true;
    tick(w);
    const v = w.document.querySelector("video");
    const frame = w.document.getElementById("wyldtube-frame");
    // Tamaño "Pequeña": 26% de 1920 = 499 px; 16:9 → 281 px.
    assert.strictEqual(v.style.width, "499px");
    assert.strictEqual(v.style.height, "281px");
    assert.strictEqual(v.style.left, Math.round((1 - 0.26 - 0.02) * 1920) + "px");
    assert.ok(frame && frame.style.display === "block");
    assert.strictEqual(frame.style.left, v.style.left);
});

test("si YouTube recoloca el vídeo, WyldTube lo devuelve a su sitio", () => {
    const w = boot();
    w.isPipPlaying = true;
    tick(w);
    const v = w.document.querySelector("video");
    const left = v.style.left;
    v.style.left = "68vw";
    tick(w);
    assert.strictEqual(v.style.left, left);
});

test("atajo amarillo → modo mover; cruceta mueve; A guarda", () => {
    const w = boot(JSON.stringify({ snapToEdges: false }));
    w.isPipPlaying = true;
    tick(w);
    const v = w.document.querySelector("video");
    const startLeft = parseInt(v.style.left, 10);
    assert.ok(key(w, 405), "el atajo debe tragarse");
    assert.ok(key(w, 37), "la cruceta no debe llegar a YouTube en modo mover");
    key(w, 37);
    assert.strictEqual(parseInt(v.style.left, 10), Math.round(startLeft - 2 * 0.025 * 1920));
    key(w, 13);
    const saved = JSON.parse(w.localStorage.getItem("wyldtube.config.v1"));
    assert.ok(Math.abs(saved.x * 1920 - parseInt(v.style.left, 10)) <= 1);
    assert.strictEqual(key(w, 37), false, "fuera del modo mover la cruceta pasa");
});

test("la ventana no se sale de la pantalla", () => {
    const w = boot();
    w.isPipPlaying = true;
    tick(w);
    key(w, 405);
    for (let i = 0; i < 80; i++) key(w, 39);
    for (let i = 0; i < 80; i++) key(w, 40);
    const v = w.document.querySelector("video");
    assert.ok(parseInt(v.style.left, 10) + parseInt(v.style.width, 10) <= 1920);
    assert.ok(parseInt(v.style.top, 10) + parseInt(v.style.height, 10) <= 1080);
});

test("R agranda y L encoge manteniendo el centro", () => {
    const w = boot();
    w.isPipPlaying = true;
    tick(w);
    key(w, 405);
    for (let i = 0; i < 5; i++) key(w, 37);
    for (let i = 0; i < 5; i++) key(w, 38);
    const v = w.document.querySelector("video");
    const cx = parseInt(v.style.left, 10) + parseInt(v.style.width, 10) / 2;
    key(w, 0x8005);
    assert.strictEqual(v.style.width, Math.round(0.32 * 1920) + "px");
    const cx2 = parseInt(v.style.left, 10) + parseInt(v.style.width, 10) / 2;
    assert.ok(Math.abs(cx - cx2) <= 1);
    key(w, 0x8004); key(w, 0x8004);
    assert.strictEqual(v.style.width, Math.round(0.2 * 1920) + "px");
});

test("al cerrar el minirreproductor se oculta el marco y sale del modo mover", () => {
    const w = boot();
    w.isPipPlaying = true;
    tick(w);
    key(w, 405);
    w.isPipPlaying = false;
    tick(w);
    assert.strictEqual(w.document.getElementById("wyldtube-frame").style.display, "none");
    assert.strictEqual(key(w, 37), false);
});

test("sin minirreproductor, el atajo abre el panel; B lo cierra", () => {
    const w = boot();
    key(w, 405);
    const panel = w.document.getElementById("wyldtube-panel");
    assert.strictEqual(panel.style.display, "block");
    assert.ok(panel.textContent.indexOf("Seguir en OverTube Mini") >= 0);
    key(w, 27);
    assert.strictEqual(panel.style.display, "none");
});

test("secuencia ↑↑↓↓←→←→ abre el panel", () => {
    const w = boot();
    [38, 38, 40, 40, 37, 39, 37].forEach(c => assert.strictEqual(key(w, c), false));
    assert.ok(key(w, 39));
    assert.strictEqual(w.document.getElementById("wyldtube-panel").style.display, "block");
});

test("panel: desactivar el relevo avisa a la parte nativa y se guarda", () => {
    const w = boot();
    key(w, 405);
    key(w, 40); key(w, 40); key(w, 40);
    key(w, 13); // cuarta opción: relevo al pulsar HOME
    assert.strictEqual(w.__xhr[w.__xhr.length - 1], "https://ho-0.wyldtube.invalid/");
    assert.strictEqual(JSON.parse(w.localStorage.getItem("wyldtube.config.v1")).handoffOnHome, false);
});

test("panel: asignar un botón de atajo nuevo", () => {
    const w = boot();
    key(w, 405);
    for (let i = 0; i < 9; i++) key(w, 40); // "Botón de atajo"
    key(w, 13);
    key(w, 0x8003); // Y
    key(w, 27);
    assert.strictEqual(JSON.stringify(w.wyldtube.config.hotkeys), "[32771]");
    key(w, 0x8003);
    assert.strictEqual(w.document.getElementById("wyldtube-panel").style.display, "block");
});

test("arrastre táctil mueve la ventana", () => {
    const w = boot(JSON.stringify({ snapToEdges: false }));
    w.isPipPlaying = true;
    tick(w);
    const frame = w.document.getElementById("wyldtube-frame");
    const v = w.document.querySelector("video");
    const left0 = parseInt(v.style.left, 10), top0 = parseInt(v.style.top, 10);
    const mk = (type, x, y) => { const e = new w.Event(type, { bubbles: true, cancelable: true }); e.touches = [{ clientX: x, clientY: y }]; return e; };
    frame.dispatchEvent(mk("touchstart", 1500, 900));
    frame.dispatchEvent(mk("touchmove", 900, 400));
    frame.dispatchEvent(mk("touchend", 900, 400));
    assert.strictEqual(parseInt(v.style.left, 10), left0 - 600);
    assert.strictEqual(parseInt(v.style.top, 10), top0 - 500);
});

function withYouTube(w) {
    const calls = [];
    const playback = { clickTrackingParams: "ctp", commandMetadata: {}, watchEndpoint: { videoId: "abc" } };
    const service = { loadedPlaybackConfig: playback, loadVideo: () => {} };
    // Como en YouTube real: mappings guarda la receta del servicio y el
    // servicio se obtiene con get().
    const mappings = new w.Map([["PlayerService", { useClass: "receta" }]]);
    w._yttv = {
        a: { mappings: mappings, get: (name) => name === "PlayerService" ? service : undefined },
        b: { instance: { resolveCommand: (cmd) => calls.push(cmd) } }
    };
    return calls;
}

test("los subtítulos se ocultan en la ventana flotante y vuelven al salir", () => {
    const w = boot();
    const player = w.document.createElement("ytlr-player");
    const wrapper = w.document.createElement("div");
    wrapper.className = "html5-video-container captions-enabled"; // contiene el vídeo: no se toca
    const video = w.document.querySelector("video");
    wrapper.appendChild(video);
    const captions = w.document.createElement("div");
    captions.className = "ytp-caption-window-container";
    const tvCaptions = w.document.createElement("ytlr-captions-renderer");
    player.appendChild(wrapper); player.appendChild(captions); player.appendChild(tvCaptions);
    w.document.body.appendChild(player);
    w.isPipPlaying = true;
    tick(w);
    assert.strictEqual(captions.style.display, "none");
    assert.strictEqual(tvCaptions.style.display, "none");
    assert.notStrictEqual(wrapper.style.display, "none", "el contenedor del vídeo no debe ocultarse");
    w.isPipPlaying = false;
    tick(w);
    assert.strictEqual(captions.style.display, "");
    assert.strictEqual(tvCaptions.style.display, "");
});

test("tocar la ventana flotante vuelve a pantalla completa en el segundo actual", () => {
    const w = boot();
    const calls = withYouTube(w);
    const video = w.document.querySelector("video");
    Object.defineProperty(video, "currentTime", { value: 83.7, configurable: true });
    w.isPipPlaying = true;
    tick(w);
    const frame = w.document.getElementById("wyldtube-frame");
    const mk = (type, x, y) => { const e = new w.Event(type, { bubbles: true, cancelable: true }); e.touches = [{ clientX: x, clientY: y }]; return e; };
    frame.dispatchEvent(mk("touchstart", 1500, 900));
    frame.dispatchEvent(mk("touchend", 1500, 900));
    assert.strictEqual(calls.length, 1);
    assert.strictEqual(calls[0].watchEndpoint.startTimeSeconds, 83);
    assert.strictEqual(calls[0].watchEndpoint.videoId, "abc");
    assert.strictEqual(w.isPipPlaying, false);
    assert.strictEqual(frame.style.display, "none");
});

test("arrastrar no vuelve a pantalla completa", () => {
    const w = boot();
    const calls = withYouTube(w);
    w.isPipPlaying = true;
    tick(w);
    const frame = w.document.getElementById("wyldtube-frame");
    const mk = (type, x, y) => { const e = new w.Event(type, { bubbles: true, cancelable: true }); e.touches = [{ clientX: x, clientY: y }]; return e; };
    frame.dispatchEvent(mk("touchstart", 1500, 900));
    frame.dispatchEvent(mk("touchmove", 1200, 700));
    frame.dispatchEvent(mk("touchend", 1200, 700));
    assert.strictEqual(calls.length, 0);
    assert.strictEqual(w.isPipPlaying, true);
});

test("A en modo mover vuelve a pantalla completa; B solo guarda", () => {
    const w = boot();
    const calls = withYouTube(w);
    w.isPipPlaying = true;
    tick(w);
    key(w, 0x800B); // R3
    key(w, 27);     // B: guardar
    assert.strictEqual(calls.length, 0);
    key(w, 0x800B);
    key(w, 13);     // A: en grande
    assert.strictEqual(calls.length, 1);
    assert.strictEqual(w.isPipPlaying, false);
});

test("detecta que la app estuvo congelada y cuánto avanzó el vídeo", () => {
    const w = boot();
    const video = w.document.querySelector("video");
    let t = 10;
    Object.defineProperty(video, "currentTime", { get: () => t, configurable: true });
    const realNow = w.Date.now;
    let fake = realNow.call(w.Date);
    w.Date.now = () => fake;
    tick(w);
    fake += 30000; t = 10;   // 30 s congelada, el vídeo no avanzó
    tick(w);
    w.Date.now = realNow;
    const log = w.wyldtube.diagnostics.join("\n");
    assert.ok(/app congelada 30 s · vídeo avanzó 0 s/.test(log), log);
});

test("envía a la parte nativa el vídeo y el segundo (id en hex)", () => {
    const w = boot();
    withYouTube(w);
    w._yttv.a.get("PlayerService").loadedPlaybackConfig.watchEndpoint.videoId = "dQw4w9WgXcQ";
    const video = w.document.querySelector("video");
    Object.defineProperty(video, "currentTime", { value: 42.9, configurable: true });
    Object.defineProperty(video, "paused", { value: false, configurable: true });
    tick(w);
    const hex = Buffer.from("dQw4w9WgXcQ").toString("hex");
    assert.ok(w.__xhr.indexOf("https://st-" + hex + "-42-1.wyldtube.invalid/") >= 0, w.__xhr.join("\n"));
    const count = w.__xhr.filter(u => u.indexOf("st-") >= 0).length;
    tick(w); // sin cambios y antes de 3 s: no se repite
    assert.strictEqual(w.__xhr.filter(u => u.indexOf("st-") >= 0).length, count);
    video.dispatchEvent(new w.Event("pause"));
    assert.strictEqual(w.__xhr.filter(u => u.indexOf("st-") >= 0).length, count + 1);
});

test("al volver de HOME continúa en el segundo que indica el Mini", () => {
    const w = boot();
    withYouTube(w);
    const video = w.document.querySelector("video");
    let played = 0;
    video.play = () => { played++; };
    w.__xhr = [];
    w.XMLHttpRequest = function () {
        this.open = (m, u) => {
            w.__xhr.push(u);
            if (u === "https://sy.wyldtube.invalid/") {
                w.__wyldtubeInbox = { resume: { id: "abc", t: 321, playing: true, at: Date.now() } };
            }
            throw new Error("bloqueada");
        };
        this.send = () => {};
    };
    w._yttv.a.get("PlayerService").loadedPlaybackConfig.watchEndpoint.videoId = "abc";
    // "abc" no es un id válido de 11 caracteres: no debe aplicarse.
    w.document.dispatchEvent(new w.Event("visibilitychange"));
    assert.strictEqual(played, 0);
    w._yttv.a.get("PlayerService").loadedPlaybackConfig.watchEndpoint.videoId = "dQw4w9WgXcQ";
    w.XMLHttpRequest = function () {
        this.open = (m, u) => {
            if (u === "https://sy.wyldtube.invalid/") {
                w.__wyldtubeInbox = { resume: { id: "dQw4w9WgXcQ", t: 321, playing: true, at: Date.now() } };
            }
            throw new Error("bloqueada");
        };
        this.send = () => {};
    };
    w.document.dispatchEvent(new w.Event("visibilitychange"));
    assert.strictEqual(video.currentTime, 321);
    assert.strictEqual(played, 1);
    assert.strictEqual(w.__wyldtubeInbox, null);
});

test("al ocultarse con el Mini instalado, YouTube se pausa", () => {
    const w = boot();
    w.__wyldtubeNative = { version: "1.0.0", hooks: 4, mini: true, sd: true };
    const video = w.document.querySelector("video");
    let paused = 0;
    Object.defineProperty(video, "paused", { value: false, configurable: true });
    video.pause = () => { paused++; };
    Object.defineProperty(w.document, "hidden", { value: true, configurable: true });
    w.document.dispatchEvent(new w.Event("visibilitychange"));
    assert.strictEqual(paused, 1);
});

test("sin el Mini instalado, ocultarse no pausa nada", () => {
    const w = boot();
    w.__wyldtubeNative = { version: "1.0.0", hooks: 4, mini: false, sd: true };
    const video = w.document.querySelector("video");
    let paused = 0;
    Object.defineProperty(video, "paused", { value: false, configurable: true });
    video.pause = () => { paused++; };
    Object.defineProperty(w.document, "hidden", { value: true, configurable: true });
    w.document.dispatchEvent(new w.Event("visibilitychange"));
    assert.strictEqual(paused, 0);
});

function withVideo(w, id, time, playing) {
    const calls = withYouTube(w);
    w._yttv.a.get("PlayerService").loadedPlaybackConfig.watchEndpoint.videoId = id;
    const video = w.document.querySelector("video");
    let isPaused = !playing;
    Object.defineProperty(video, "currentTime", { value: time, writable: true, configurable: true });
    Object.defineProperty(video, "paused", { get: () => isPaused, configurable: true });
    video.pause = () => { isPaused = true; };
    video.play = () => { isPaused = false; };
    return { calls, video };
}

test("al pulsar HOME, wyldtube.js pasa el vídeo al Mini (cerrar YouTube) y pausa", () => {
    const w = boot();
    w.__wyldtubeNative = { version: "1.2.0", hooks: 4, mini: true, sd: true };
    const { video } = withVideo(w, "dQw4w9WgXcQ", 75.4, true);
    Object.defineProperty(w.document, "hidden", { value: true, configurable: true });
    w.document.dispatchEvent(new w.Event("visibilitychange"));
    const hex = Buffer.from("dQw4w9WgXcQ").toString("hex");
    assert.ok(w.__xhr.indexOf("https://mp-" + hex + "-75-c.wyldtube.invalid/") >= 0, w.__xhr.join("\n"));
    assert.strictEqual(video.paused, true);
});

test("al volver a primer plano se le pide al Mini que devuelva el vídeo (tb)", () => {
    const w = boot();
    w.__xhr = [];
    w.document.dispatchEvent(new w.Event("visibilitychange"));
    assert.strictEqual(w.__xhr[0], "https://tb.wyldtube.invalid/");
});

test("panel: Pasar al minirreproductor envía mp y avisa en pantalla", () => {
    const w = boot(JSON.stringify({ closeOnHandoff: false }));
    w.__wyldtubeNative = { version: "1.2.0", hooks: 4, mini: true, sd: true };
    withVideo(w, "dQw4w9WgXcQ", 12, true);
    key(w, 405);
    key(w, 13);
    const hex = Buffer.from("dQw4w9WgXcQ").toString("hex");
    assert.strictEqual(w.__xhr[w.__xhr.length - 1], "https://mp-" + hex + "-12-k.wyldtube.invalid/");
    assert.ok(/Pasando a OverTube Mini/.test(w.document.body.textContent));
});

test("panel: sin Mini instalado, Pasar al minirreproductor no hace nada", () => {
    const w = boot();
    w.__wyldtubeNative = { version: "1.2.0", hooks: 4, mini: false, sd: true };
    withVideo(w, "dQw4w9WgXcQ", 12, true);
    key(w, 405);
    key(w, 13);
    assert.ok(w.__xhr.every(u => u.indexOf("mp-") < 0));
});

test("panel: cambiar «Cerrar YouTube al pasar al Mini» avisa con cy-0", () => {
    const w = boot();
    key(w, 405);
    key(w, 40);
    key(w, 13);
    assert.strictEqual(w.__xhr[w.__xhr.length - 1], "https://cy-0.wyldtube.invalid/");
    assert.strictEqual(JSON.parse(w.localStorage.getItem("wyldtube.config.v1")).closeOnHandoff, false);
});

test("al reabrir YouTube abre el vídeo del Mini y sigue en su segundo", () => {
    const w = boot();
    const { calls, video } = withVideo(w, "otroVideo01", 3, true);
    w.__wyldtubeInbox = { resume: { id: "dQw4w9WgXcQ", t: 200, playing: true, open: true, at: Date.now() } };
    tick(w);  // sincroniza: lee el buzón y abre el vídeo
    assert.strictEqual(calls.length, 1);
    assert.strictEqual(calls[0].watchEndpoint.videoId, "dQw4w9WgXcQ");
    assert.strictEqual(calls[0].watchEndpoint.startTimeSeconds, 200);
    // YouTube carga el vídeo pero empieza en otro segundo: se corrige.
    w._yttv.a.get("PlayerService").loadedPlaybackConfig.watchEndpoint.videoId = "dQw4w9WgXcQ";
    video.currentTime = 0;
    tick(w);
    assert.strictEqual(video.currentTime, 200);
    tick(w);
    assert.strictEqual(calls.length, 1, "no debe volver a abrirlo");
});

test("botón minirreproductor de YouTube: pasa el vídeo al Mini una sola vez", () => {
    const w = boot();
    w.__wyldtubeNative = { version: "1.2.1", hooks: 4, mini: true, sd: true };
    withVideo(w, "dQw4w9WgXcQ", 50, true);
    w.isPipPlaying = true;
    tick(w);
    tick(w);
    const hex = Buffer.from("dQw4w9WgXcQ").toString("hex");
    const sent = w.__xhr.filter(u => u === "https://mp-" + hex + "-50-c.wyldtube.invalid/");
    assert.strictEqual(sent.length, 1, w.__xhr.join("\n"));
});

test("botón minirreproductor con la opción desactivada: solo ventana dentro de YouTube", () => {
    const w = boot(JSON.stringify({ pipToMini: false }));
    w.__wyldtubeNative = { version: "1.2.1", hooks: 4, mini: true, sd: true };
    withVideo(w, "dQw4w9WgXcQ", 50, true);
    w.isPipPlaying = true;
    tick(w);
    assert.ok(w.__xhr.every(u => u.indexOf("mp-") < 0));
});

test("panel: comprueba el canal con la parte nativa (pg) y lo muestra", () => {
    const w = boot();
    key(w, 405);
    assert.ok(w.__xhr.indexOf("https://pg-1.wyldtube.invalid/") >= 0);
    assert.ok(/SIN RESPUESTA/.test(w.document.getElementById("wyldtube-panel").textContent));
    key(w, 27);
    w.XMLHttpRequest = function () {
        this.open = (m, u) => { if (u.indexOf("https://pg-") === 0) w.__wyldtubePong = { n: "2", ordenes: 7, estados: 3, tipo: 6, ultimo: "relevo" }; };
        this.send = () => {};
    };
    key(w, 405);
    const text = w.document.getElementById("wyldtube-panel").textContent;
    assert.ok(/Canal con la parte nativa: OK · 7 órdenes/.test(text), text);
});

function settingsPopup(uniqueId) {
    const item = (title, icon) => ({ compactLinkRenderer: { title: { simpleText: title }, icon: { iconType: icon } } });
    const items = [item("Calidad", "SETTINGS_QUALITY"), item("Subtítulos", "CLOSED_CAPTION"),
                   item("Audio", "VOLUME_UP"), item("Velocidad", "SLOW_MOTION_VIDEO")];
    return { items, command: { openPopupAction: { uniqueId, popup: { overlaySectionRenderer: { overlay: {
        overlayTwoPanelRenderer: { actionPanel: { overlayPanelRenderer: { content: {
            overlayPanelItemListRenderer: { items } } } } } } } } } } };
}

test("el vídeo se detecta con la forma real de _yttv (entry.get), no con mappings", () => {
    const w = boot();
    w.__wyldtubeNative = { version: "1.2.2", hooks: 4, mini: true, sd: true };
    withVideo(w, "dQw4w9WgXcQ", 30, true);
    w.__xhr = [];
    tick(w);
    const hex = Buffer.from("dQw4w9WgXcQ").toString("hex");
    assert.ok(w.__xhr.indexOf("https://st-" + hex + "-30-1.wyldtube.invalid/") >= 0, w.__xhr.join("\n"));
    assert.ok(w.__lg.indexOf("video detectado dQw4w9WgXcQ") >= 0, w.__lg.join(" | "));
});

test("sin servicio de YouTube, el vídeo se saca de la dirección #/watch?v=", () => {
    const w = boot();
    w.location.hash = "#/watch?v=dQw4w9WgXcQ&resume";
    const video = w.document.querySelector("video");
    Object.defineProperty(video, "currentTime", { value: 9, configurable: true });
    Object.defineProperty(video, "paused", { get: () => false, configurable: true });
    w.__xhr = [];
    tick(w);
    const hex = Buffer.from("dQw4w9WgXcQ").toString("hex");
    assert.ok(w.__xhr.indexOf("https://st-" + hex + "-9-1.wyldtube.invalid/") >= 0, w.__xhr.join("\n"));
});

test("si suena algo sin id, queda apuntado una vez en el registro", () => {
    const w = boot();
    w._yttv = { a: { mappings: new w.Map() } };
    const video = w.document.querySelector("video");
    Object.defineProperty(video, "paused", { get: () => false, configurable: true });
    tick(w); tick(w);
    assert.strictEqual(w.__lg.filter(l => l.indexOf("sin id") === 0).length, 1, w.__lg.join(" | "));
    assert.ok(w.__lg[0].indexOf("tizentube si") > 0, w.__lg.join(" | "));
});

test("el menú Configuración del vídeo recibe la entrada OverTube Mini y la pasa al Mini", () => {
    const w = boot();
    w.__wyldtubeNative = { version: "1.2.2", hooks: 4, mini: true, sd: true };
    const { calls, video } = withVideo(w, "dQw4w9WgXcQ", 41, true);
    tick(w);
    const resolve = w._yttv.b.instance.resolveCommand;
    const popup = settingsPopup("playback-settings");
    resolve(popup.command);
    assert.strictEqual(popup.items.length, 5);
    const entry = popup.items[2].compactLinkRenderer;
    assert.strictEqual(entry.title.simpleText, "OverTube Mini (ventana flotante)");
    assert.strictEqual(calls[calls.length - 1], popup.command, "el menú debe seguir abriéndose");
    // Abrirlo otra vez no duplica la entrada.
    resolve(popup.command);
    assert.strictEqual(popup.items.length, 5);
    // Pulsarla: cierra el menú y pasa el vídeo al Mini cerrando YouTube.
    const timers = [];
    w.setTimeout = (fn) => { timers.push(fn); return 1; };
    w.__xhr = [];
    assert.strictEqual(resolve(entry.serviceEndpoint), true);
    assert.strictEqual(calls[calls.length - 1].signalAction.signal, "POPUP_BACK");
    timers.forEach(f => f());
    const hex = Buffer.from("dQw4w9WgXcQ").toString("hex");
    assert.ok(w.__xhr.indexOf("https://mp-" + hex + "-41-c.wyldtube.invalid/") >= 0, w.__xhr.join("\n"));
    assert.strictEqual(video.paused, true);
    assert.ok(w.__lg.indexOf("menu: pulsada") >= 0 && w.__lg.indexOf("menu playback-settings") >= 0,
              w.__lg.join(" | "));
});

test("la entrada también aparece si el menú cambia de nombre pero tiene Velocidad", () => {
    const w = boot();
    w.__wyldtubeNative = { version: "1.2.2", hooks: 4, mini: true, sd: true };
    withVideo(w, "dQw4w9WgXcQ", 1, true);
    tick(w);
    const popup = settingsPopup("otro-nombre");
    w._yttv.b.instance.resolveCommand(popup.command);
    assert.strictEqual(popup.items[2].compactLinkRenderer.title.simpleText, "OverTube Mini (ventana flotante)");
});

test("sin el Mini instalado el menú no cambia, y otros menús nunca", () => {
    const w = boot();
    w.__wyldtubeNative = { version: "1.2.2", hooks: 4, mini: false, sd: true };
    withVideo(w, "dQw4w9WgXcQ", 1, true);
    tick(w);
    const popup = settingsPopup("playback-settings");
    w._yttv.b.instance.resolveCommand(popup.command);
    assert.strictEqual(popup.items.length, 4);
    w.__wyldtubeNative.mini = true;
    const other = settingsPopup("x");
    other.items.forEach(i => { i.compactLinkRenderer.icon.iconType = "SHARE"; });
    w._yttv.b.instance.resolveCommand(other.command);
    assert.strictEqual(other.items.length, 4);
});

test("si TizenTube envuelve resolveCommand después, no se parchea dos veces", () => {
    const w = boot();
    w.__wyldtubeNative = { version: "1.2.2", hooks: 4, mini: true, sd: true };
    withVideo(w, "dQw4w9WgXcQ", 1, true);
    tick(w);
    const inst = w._yttv.b.instance;
    const ours = inst.resolveCommand;
    inst.resolveCommand = function (c, n) { return ours.call(this, c, n); }; // «TizenTube»
    tick(w); tick(w);
    const popup = settingsPopup("playback-settings");
    inst.resolveCommand(popup.command);
    assert.strictEqual(popup.items.length, 5);
});

test("sonda de red: resume las peticiones de audio y la respuesta del reproductor", async () => {
    const w = boot(null, true);
    const x = new w.XMLHttpRequest();
    x.open("GET", "https://rr1.googlevideo.com/videoplayback?itag=251&c=TVHTML5&n=abc&sig=xyz&range=0-100");
    const y = new w.XMLHttpRequest();
    y.open("POST", "https://rr1.googlevideo.com/videoplayback?sabr=1&c=TVHTML5&pot=q");
    const p = new w.XMLHttpRequest();
    p.open("POST", "https://www.youtube.com/youtubei/v1/player?key=x");
    p.responseText = JSON.stringify({ playabilityStatus: { status: "OK" }, streamingData: {
        adaptiveFormats: [{ url: "u" }, { signatureCipher: "s" }, { signatureCipher: "t" }],
        serverAbrStreamingUrl: "https://x/sabr" } });
    p.listeners.load();
    // Repetir la misma petición no añade líneas.
    const z = new w.XMLHttpRequest();
    z.open("GET", "https://rr1.googlevideo.com/videoplayback?itag=251&c=TVHTML5&n=abc&sig=xyz&range=0-100");
    assert.deepStrictEqual(w.__lg.filter(l => /^(gv|pl) /.test(l)),
        ["gv xG i251 TVHTML5 rng", "gv xP i- TVHTML5 sp", "pl OK u1 c2 sabr"]);
    // fetch también pasa por la sonda, y la página recibe su respuesta intacta.
    w.__fetchBody = JSON.stringify({ playabilityStatus: { status: "LOGIN_REQUIRED" } });
    await w.fetch("https://www.youtube.com/youtubei/v1/player", { method: "POST" });
    await new Promise(r => setTimeout(r, 10));
    assert.ok(w.__lg.indexOf("pl LOGIN_ u0 c0") >= 0, w.__lg.join(" | "));
    assert.strictEqual(w.__fetched.length, 1);
});

Promise.all(pending).then(() => {
    console.log(failures ? failures + " prueba(s) fallida(s)" : "Todas las pruebas pasaron");
    process.exit(failures ? 1 : 0);
});
