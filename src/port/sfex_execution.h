/* Identidad de los savestates y repeticiones del port. psxrecomp la calcula con el
 * contenido de sus fuentes, asi que cambiaba al sacar uno aunque el juego corriera
 * igual. Aqui queda fija la que ya tienen los archivos guardados: cambiarla (los 64
 * digitos y PSX_EXECUTION_COOKIE = los primeros 8) SOLO si un estado viejo deja de
 * servir de verdad. */
#pragma once
#define PSX_EXECUTION_ENHANCED 1
#define PSX_EXECUTION_NAME "ENHANCED"
#define PSX_EXECUTION_ID "7aa7305a4ea2fb398c58d16892b677f575378a8c780bac3e018586274eddb795"
#define PSX_EXECUTION_COOKIE 0x7aa7305au
