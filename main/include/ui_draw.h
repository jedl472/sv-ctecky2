/*
 * Čistý renderer: pouze vykresluje aktuální ui_state_t na displej.
 * Nemění stav UI ani nečte fronty.
 */

#pragma once

#include "ui.h"

void ui_render(const ui_state_t *ui);
