"""Autoriza tu cuenta de Spotify y muestra el token para secrets.h."""

import getpass
import json
import secrets
import time
import webbrowser
from http.server import BaseHTTPRequestHandler, HTTPServer
from urllib.parse import parse_qs, urlencode, urlsplit

import requests

REDIRECT = "http://127.0.0.1:8888/callback"
SCOPES = "user-read-playback-state user-modify-playback-state"


def authorize(client_id):
    state = secrets.token_urlsafe(32)
    answer = {}

    class Callback(BaseHTTPRequestHandler):
        def do_GET(self):
            target = urlsplit(self.path)
            args = parse_qs(target.query)
            if target.path != "/callback" or args.get("state") != [state]:
                self.send_error(400, "Solicitud de autorizacion no valida")
                return
            answer.update(args)
            self.send_response(200)
            self.end_headers()
            self.wfile.write(b"Vuelve a la terminal para continuar.")

        def log_message(self, _format, *_args):
            pass

    params = {
        "client_id": client_id,
        "response_type": "code",
        "redirect_uri": REDIRECT,
        "scope": SCOPES,
        "state": state,
    }
    url = "https://accounts.spotify.com/authorize?" + urlencode(params)
    with HTTPServer(("127.0.0.1", 8888), Callback) as server:
        server.timeout = 1
        print("Autoriza tu cuenta en el navegador. Si no abrió, usa esta URL:")
        print(url)
        webbrowser.open(url)
        deadline = time.monotonic() + 180
        while not answer and time.monotonic() < deadline:
            server.handle_request()
    return answer.get("code", [None])[0]


def main():
    client_id = input("Client ID de Spotify: ").strip()
    client_secret = getpass.getpass("Client Secret de Spotify: ").strip()
    if not client_id or not client_secret:
        raise SystemExit("Client ID y Client Secret son obligatorios.")
    code = authorize(client_id)
    if not code:
        raise SystemExit("No se obtuvo autorización.")
    try:
        response = requests.post(
            "https://accounts.spotify.com/api/token",
            auth=(client_id, client_secret),
            data={"grant_type": "authorization_code", "code": code, "redirect_uri": REDIRECT},
            timeout=15,
        )
        response.raise_for_status()
        token = response.json().get("refresh_token")
    except (requests.RequestException, ValueError):
        raise SystemExit("Spotify no pudo entregar el refresh token.") from None
    if not token:
        raise SystemExit("Spotify no devolvió un refresh token.")
    print("Copia esta línea a tu archivo local secrets.h:")
    print(f"const char* SPOTIFY_REFRESH_TOKEN = {json.dumps(token)};")


if __name__ == "__main__":
    main()
