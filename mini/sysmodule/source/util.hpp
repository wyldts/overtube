#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// Registro en sdmc:/config/wyldtube/log.txt (se vacía al arrancar).
void LogInit();
void Log(const char* format, ...) __attribute__((format(printf, 1, 2)));

// Archivos enteros.
bool ReadWholeFile(const char* path, std::string& out, std::size_t max_size);
// Escribe en <path>.tmp y lo renombra, para que los lectores no vean el
// archivo a medias.
bool WriteWholeFile(const char* path, const void* data, std::size_t size);
// Lo mismo con <size> bytes a cero, escritos a trozos (sin pedir un bloque
// grande de memoria, que con el vídeo en marcha puede no haber).
bool WriteZeroFile(const char* path, std::size_t size);
bool FileExists(const char* path);

// Milisegundos desde el arranque.
int64_t NowMs();

// Memoria casi agotada: malloc ya tuvo que usar la reserva de emergencia
// (main.cpp). Lo pone el manejador de new; el bucle principal lo registra.
extern volatile bool g_low_memory;

// Tamaño del montón del Mini (main.cpp).
extern std::size_t g_heap_size;           // el montón que se consiguió al arrancar
extern std::size_t g_heap_free_at_start;  // memoria libre del sistema en ese momento
extern std::size_t g_heap_first_try;      // primer tamaño pedido
