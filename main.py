import csv
import threading, time
import serial
from datetime import datetime
from fastapi import FastAPI, HTTPException

app = FastAPI()  # créer un objet FastAPI pour gérer les requêtes HTTP

verrou = (
    threading.Lock()
)  # verrou pour protéger l'accès aux variables partagées entre la lecture de l'aquisition, l'écriture dans le csv et les requêtes HTTP
derniere_trame = None  # dernier dictionnaire valide reçu
instant_reception = None  # l'instant quand on enregistre la trame dans le csv (s)

# Parametres arduino
PORT_SERIE = "COM9"
BAUDRATE = 9600
# le statut
recording = False
rows_saved = 0
# csv
csv_file = None
writer = None

# faire des tests
# ligne = "12,3450,4.2,530,3,SURVEILLANCE,\n" #trame de test


def lecteur():
    # ce sont des variables globales qui sont modifié par la fonction et accessible ailleurs
    global derniere_trame, instant_reception, rows_saved

    with serial.Serial(PORT_SERIE, BAUDRATE, timeout=1) as ser:
        while True:
            try:
                # récupère la trame du port série
                trame = (
                    ser.readline().decode("utf-8").strip()
                )  # format de la trame : sequence,t_ms,angle_deg,sound_rms,sound_count,state
                # print(repr(trame))
                # découpe la trame en morceaux avec la virgule comme séparateur
                morceaux = trame.split(",")
                if (
                    len(morceaux) == 7
                ):  # on vérifie qu'on a bien 7 éléments comme attendu
                    sequence = int(morceaux[0])
                    t_ms = int(morceaux[1])
                    angle_deg = float(morceaux[2])
                    sound_rms = float(morceaux[3])
                    sound_count = int(morceaux[4])
                    state = str(morceaux[5])
                    # ne prend pas le dernier élément qui est vide
                    # format d'entrée pour fastAPI est un dictionnaire
                    trame_dict = {
                        "sequence": sequence,
                        "t_ms": t_ms,
                        "angle_deg": angle_deg,
                        "sound_rms": sound_rms,
                        "sound_count": sound_count,
                        "state": state,
                    }  # tes 6 variables
                    print(trame_dict)
                    with verrou:
                        derniere_trame = trame_dict
                        instant_reception = (
                            time.monotonic()
                        )  # on a l'horodatatge de la dernière trame
                        # on écrit la trame dans le fichier CSV à la condition que l'enregistrement soit actif
                        if recording:
                            writer.writerow(
                                [
                                    sequence,
                                    t_ms,
                                    angle_deg,
                                    sound_rms,
                                    sound_count,
                                    state,
                                ]
                            )
                            csv_file.flush()  # écrire immédiatement dans le fichier pour éviter de perdre des données en cas de plantage
                            rows_saved += 1
            except ValueError:
                pass
            except Exception as e:
                print("Erreur :", e)


# commande pour démarrer le serveur : uvicorn main:app
# permet de faire tourner la fonction lecteur en parrallèle du serveur
threading.Thread(target=lecteur, daemon=True).start()


# pour faire une requete http pour démarrer et arrêter l'enregistrement
@app.post("/start")
def start():
    global recording, rows_saved, csv_file, writer
    with verrou:
        # initialisation du fichier CSV
        if (
            csv_file
        ):  # si le fichier est déjà ouvert, on le ferme avant d'en ouvrir un nouveau
            csv_file.close()

        nom = datetime.now().strftime(
            "mesures_%Y%m%d_%H%M%S.csv"
        )  # nom du csv avec la date et l'heure du début de l'enregistrement
        csv_file = open(nom, "w", newline="", encoding="utf-8")
        writer = csv.writer(csv_file)
        writer.writerow(
            ["sequence", "t_ms", "angle_deg", "sound_rms", "sound_count", "state"]
        )  # l'en-tête exact
        rows_saved = 0  # nouveau fichier : repart à 0
        recording = True
    return {"recording": recording}


@app.post("/stop")
def stop():
    global recording, csv_file
    with verrou:
        recording = (
            False  # comme on arrete l'enregistrement, on passe la variable à false
        )
        # csv_file est vrai quand le fichier est ouvert et faux quand il est fermé
        if csv_file:
            csv_file.close()
            csv_file = None
    return {"recording": recording}


# obtenir la dernière trame avec la requête HTTPS
@app.get("/latest")
def get_latest():
    with verrou:
        if derniere_trame is None:
            raise HTTPException(status_code=503, detail="Aucune mesure reçue")
        return derniere_trame


@app.get("/status")
def get_status():
    with verrou:
        if instant_reception is not None:
            age_s = time.monotonic() - instant_reception
            return {
                "recording": recording,  # enregistrement
                "rows_saved": rows_saved,  # nombre de lignes de données
                "age_ms": age_s
                * 1000,  # âge de la dernière réception valide converti en millisecondes
                "fresh": age_s <= 1,  # réception récente ou non
            }
        else:
            return {
                "recording": recording,  # enregistrement
                "rows_saved": rows_saved,  # nombre de lignes de données
                "age_ms": None,  # valeur par défaut
                "fresh": False,
            }
