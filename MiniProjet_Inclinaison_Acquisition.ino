
#include <math.h>
#include <Arduino_LSM9DS1.h>
#include "AudioTD.h"


// LED
const int LED_Pin = 12;
int LED_State = LOW;  // Initialise la LED éteinte


// Détection sonore
bool microPret = false;
const float SEUIL_HAUT_SON = 800;
const float SEUIL_BAS_SON = 400;
const unsigned long PERIODE_BAS = 100;  // // durée pendant laquelle le signal reste en dessus du seuil bas (ms) avant de réarmer

bool arm = true;                    // Initialise l'armement
unsigned long ancien_TimerBas = 0;  //  chronomètre permettant de mesurer la durée pendant laquelle le signal reste en dessous du SEUIL_BAS_SON
unsigned long debutBas = 0;         // instant où le niveau est passé sous le seuil bas
int compteur = 0;                   // Variable qui compte le nombre d'événements
float niveau = 0;                   // dernier niveau sonore


// Inclinaison
const float ANGLE_HAUT = 15;
const float ANGLE_BAS = 10;
const unsigned long PERIODE_ATTENTE = 500;  // durée maximale avant de déclecnher l'état d'ALERTE (ms)
unsigned long timer_ATTENTE = 0;            // Chronomètre permettant de mesurer la durée pendant laquelle l'angle reste au dessus des 15°

const unsigned long periode = 20;  // mesure d'angle toutes les 20 ms
unsigned long dernier_instant = 0;

const float alpha = 0.2;  // coeffficient pour le filtre
float angle_brut = 0;     // dernier angle mesuré
float angle_filtre = 0;   // angle relatif filtré
float angle_abs = 0;
float ref = 0;
bool referenceEnregistree = false;

// Bouton
const int buttonPin = 11;
int buttonState = HIGH;
int ancienButtonState = HIGH;

//  Machine d'états
enum Etat { INIT,          //0
            SURVEILLANCE,  //1
            ATTENTE,       //2
            ALERTE };      //3
Etat etat = INIT;

// Transmission
const unsigned long periode_TRA = 100;  // durée d'attente avant la prochaine transmission
unsigned long timer_TRA = 0;            // chronomètre pour la transmission
int seq = 0;





void setup() {
  Serial.begin(9600);
  while (!Serial)
    ;
  microPret = demarrerMicro();
  if (!microPret) {
    signalerErreurMicro();
  }


  pinMode(buttonPin, INPUT);
  pinMode(LED_Pin, OUTPUT);
  digitalWrite(LED_Pin, LOW);


  if (!IMU.begin()) {
    while (1)
      ;
  }
}

// On compte les évenements sonores.
int compteur_sonore(float niveau) {

  bool etatPrecedentArm = arm;  // On stocke l'ancienne valeur de arm

  if (niveau >= SEUIL_HAUT_SON) {  // Lorsqu'on dépasse le seuil haut, on désarme
    arm = false;

  } else if (niveau < SEUIL_BAS_SON && (millis() - ancien_TimerBas) > PERIODE_BAS) {  // Lorsqu'on reste en dessous du seuil bas pendant 100ms, on arme.
    ancien_TimerBas = millis();                                                       // On réinitialise le timer du seuil bas  à l'instant actuel
    arm = true;
  }


  // Arm doit passer de l'état faux à l'état vrai pour qu'on puisse compter l'événement
  if (arm && !etatPrecedentArm) {
    compteur++;  // On incrémente le compteur
  }
  return compteur;  // On renvoie le nombre d'événement
}

// on calcul l'angle à partir des valeurs mesurées par l'IMU
float calcul_angle() {
  float ax, ay, az;
  unsigned long maintenant = millis();
  // assurer que la mesure se fait tous les 20 ms
  if (maintenant - dernier_instant >= periode) {
    dernier_instant = maintenant;

    if (IMU.accelerationAvailable()) {
      IMU.readAcceleration(ax, ay, az);
      // formule pour le calcul de l'angle 
      float angle_brut = atan2(ax, sqrt(ay * ay + az * az)) * 180.0f / PI;


      // Calcul uniquement si la référence existe ()
      if (referenceEnregistree) {
        float angle_relatif = angle_brut - ref;
        angle_filtre = angle_filtre + alpha * (angle_relatif - angle_filtre);
      }
    }
  }

  return abs(angle_filtre);
}
// conversione en toute lettres les états
const char* conv_NomEtat(int e) {
  switch (e) {
    case INIT: return "INIT";
    case SURVEILLANCE: return "SURVEILLANCE";
    case ATTENTE: return "ATTENTE";
    case ALERTE: return "ALERTE";
    default: return "INCONNU";
  }
}

// fonction pour transmettre les données selon la trame : sequence;t_ms; angle; niveau sonore; compteur sonore; etat
void transmission(int sequence, float angle, float niveau_sonore, int nb, const char* etatActuel) {
  Serial.print(sequence);
  Serial.print(",");
  Serial.print(millis());  // durée depuis la mise en route de la carte
  Serial.print(",");
  Serial.print(angle);
  Serial.print(",");
  Serial.print(niveau_sonore);
  Serial.print(",");
  Serial.print(nb);
  Serial.print(",");
  Serial.print(etatActuel);
  Serial.print(",\n");
};

void loop() {
  buttonState = digitalRead(buttonPin);
  bool appui = (buttonState == LOW && ancienButtonState == HIGH);  // quand on appuie, on passe de HIGH à LOW

  angle_abs = calcul_angle();
  if (etat == INIT) {
    if (appui && !referenceEnregistree) {  // On passe de l'état initial à la surveillance, lorsque on appuie pour la première fois sur le bouton..

      ref = angle_brut;  // initialise l'angle
      referenceEnregistree = true;
      etat = SURVEILLANCE;
    }
  } else {
    // compte les évenement sonores
    if (microPret && lireNiveauSonore(niveau)) {
      compteur = compteur_sonore(niveau);
    }

    // on transmet la trame toute les périodes de durée periode_TRA.
    unsigned long maintenant = millis();
    if (maintenant - timer_TRA > periode_TRA) {
      transmission(seq, angle_abs, niveau, compteur, conv_NomEtat(etat));
      seq++;
      timer_TRA = maintenant;
    }

    // on définit les règles de transistions
    switch (etat) {
      case SURVEILLANCE:
        if (angle_abs > ANGLE_HAUT) {  // si on dépasse l'angle de 15°, on passe à l'état d'attente
          etat = ATTENTE;
          timer_ATTENTE = millis();  // on lance le chronomètre
        }
        break;

      case ATTENTE:
        if (angle_abs <= ANGLE_HAUT && (millis() - timer_ATTENTE) < PERIODE_ATTENTE) {  // Si on passe en dessous du seuil d'angle autorisé et en moins de 500ms alors on revient à l'état de surveillance
          etat = SURVEILLANCE;
        } else if ((millis() - timer_ATTENTE) >= PERIODE_ATTENTE) {  // On est au dessus des 15 °, on vérifie qu'on est au dessus du temps d'attente pour passer en état d'alerte
          etat = ALERTE;
          LED_State = HIGH;
          digitalWrite(LED_Pin, LED_State);  // on allume la LED
        }
        break;

      case ALERTE:

        if (appui && angle_abs < ANGLE_BAS) {  // si on appui sur le bouton et on est en dessous du seuil d'angle de 10° alors on revient à l'état de surveillance.
          etat = SURVEILLANCE;
          LED_State = LOW;
          digitalWrite(LED_Pin, LED_State);  // On éteint la LED
        }

        break;

      default:
        break;
    }
  }
}
