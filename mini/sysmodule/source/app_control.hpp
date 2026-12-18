#pragma once

// Cierra la aplicación abierta solo si es YouTube (nunca un juego). Se usa
// cuando YouTube pide pasar el vídeo al Mini "y cerrar": así no queda como
// abierta y se puede abrir otro juego.
bool CloseYouTubeIfRunning();
