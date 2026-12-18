#pragma once

#include "http.hpp"

#include <functional>
#include <string>

// Sesión de YouTube con el inicio por código del cliente de TV (el mismo que
// usa la app de YouTube de las teles): el Mini pide un código, el usuario lo
// escribe en youtube.com/activate desde el móvil y YouTube da una clave
// (refresh token) que queda en cuenta.txt. Solo sirve para las listas ("Para
// ti", "Suscripciones"); la reproducción sigue sin sesión.
namespace account {

// ¿Hay sesión guardada?
bool SignedIn();

// Inicio de sesión en un hilo propio (puede esperar hasta 30 min a que se
// escriba el código): escribe el código en login.txt y espera a que se
// acepte. Otra llamada empieza de nuevo; CancelLogin lo para. Hilo principal.
void StartLogin();
void CancelLogin();
// Al salir del Mini.
void Shutdown();

// Borra la sesión (y la anula en Google).
void Logout(Http& http);

// Cabecera "Authorization: Bearer ..." vigente (la renueva si caducó). Vacía
// si no hay sesión o falla; error dice por qué.
std::string AuthorizationHeader(Http& http, std::string& error);

}  // namespace account
