/*
 * talkie.h — talkie-walkie ESP-NOW (app_talkie.c).
 */
#pragma once
#include <stdbool.h>

/* bouton BOOT appuyé (tâche app) : true si le talkie écoute et prend
 * l'appui pour parler (émission tant qu'il reste enfoncé) */
bool talkie_boot_ptt(void);

/* émission en cours (micro + radio) : pas d'écriture en flash interne,
 * qui figerait les deux cœurs et couperait la voix (mc_port.cpp) */
bool talkie_tx_busy(void);
