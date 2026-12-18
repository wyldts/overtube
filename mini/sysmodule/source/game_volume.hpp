#pragma once

// Volumen de la aplicación abierta (el juego), aparte del de WyldTube Mini.
// Usa aud:a (FW 11.0.0+) con el pid del juego, como sys-tune. El sistema lo
// devuelve a su valor en algunos momentos (al cambiar de applet, por ejemplo),
// así que mientras no esté al 100 % se vuelve a poner cada poco.
namespace game_volume {

// 0-100. Al volver a 100 se deja una vez el juego al 100 % y no se toca más.
void Set(int percent);
int Get();
// Desde el bucle del reproductor (va limitado a una vez cada 100 ms).
void Tick();
// Al cerrar el Mini: el juego vuelve al 100 %.
void Shutdown();

}  // namespace game_volume
