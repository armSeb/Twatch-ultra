/*
 * mc_alert.h — alerte MeshCore : message privé, ou mention « @[nom] » sur un
 * canal ou un salon.
 *
 *   - vibration à elle (deux coups brefs puis un long), distincte de celle
 *     des notifications de l'iPhone ; jamais en mode Nuit ni en Ne pas
 *     déranger, au plus une toutes les 8 s pour une rafale ;
 *   - l'écran ne s'allume pas : une carte plein écran attend le prochain
 *     allumage (bouton, poignet, double tap). Écran déjà allumé : elle glisse
 *     tout de suite par-dessus. Toucher = la conversation dans l'app
 *     MeshCore ; glisser ou bouton = fermer ; écran éteint = vue, oubliée ;
 *   - un message déjà lu entre-temps (montre ou app iPhone) n'est pas montré.
 *
 * Rien tant que l'app MeshCore de l'iPhone est branchée (l'iPhone prévient
 * lui-même, mc_port.cpp). Réglage « Alerte messages » (settings.mesh_alert).
 * Tâche app uniquement, sauf le rappel de la tâche mesh (mc_alert_init).
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

void mc_alert_init(void);                          /* branche le rappel de la tâche mesh */
void mc_alert_on_event(uint32_t seq, uint8_t why); /* EV_MESH_ALERT */
void mc_alert_on_wake(void);                       /* écran rallumé : carte en attente */
void mc_alert_on_sleep(void);                      /* écran éteint : carte vue, retirée */
bool mc_alert_visible(void);
void mc_alert_hide(void);                          /* sans animation (appel entrant…) */
bool mc_alert_back(void);                          /* bouton : ferme la carte ; true si fait */
