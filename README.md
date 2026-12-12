<h1 align="center"><picture><source media="(prefers-reduced-motion: reduce)" srcset="./docs/media/titulos/spotify-esp32.png"><img src="./docs/media/titulos/spotify-esp32.gif" alt="Spotify en ESP32" width="304" height="52"></picture> <img src="./docs/media/dot-saluda.gif" width="54" height="54" alt="Dot saluda"></h1>

<p align="center"><strong>Una pantalla táctil que acompaña lo que escuchas en Spotify.</strong><br>
Muestra la portada, la canción y la letra, y permite controlar el dispositivo que está reproduciendo.</p>

<p align="center">
  <img alt="Lenguaje C++" src="https://img.shields.io/badge/C%2B%2B-Firmware-2368a0?logo=cplusplus">
  <img alt="Arduino IDE" src="https://img.shields.io/badge/Arduino-IDE-00878F?logo=arduino">
  <img alt="Python para OAuth" src="https://img.shields.io/badge/Python-OAuth-3776AB?logo=python">
  <img alt="Spotify Web API" src="https://img.shields.io/badge/Spotify-Web%20API-137d43?logo=spotify">
</p>

<p align="center"><a href="#galeria">Galería</a> · <a href="#como-funciona-por-dentro">Arquitectura</a> · <a href="#placa-y-conexiones">Hardware</a> · <a href="#instalacion">Instalación</a></p>

<h2 id="funciones-principales" align="center"><picture><source media="(prefers-reduced-motion: reduce)" srcset="./docs/media/titulos/funciones-principales.png"><img src="./docs/media/titulos/funciones-principales.gif" alt="Funciones principales" width="308" height="44"></picture></h2>

| Vista | Qué puedes hacer |
| --- | --- |
| **Música** | Ver portada, pista, artista y progreso. Pausar, reanudar, saltar pistas, ajustar el volumen, activar aleatorio y cambiar el modo de repetición. |
| **Letra** | Seguir la línea actual en canciones con letra sincronizada. Leer por páginas cuando solo hay texto. |
| **Artista** | Ver el nombre, los géneros y la biografía cuando los servicios los proporcionan. |

El fondo tiene olas animadas. La portada determina el color del fondo, los botones y la barra de progreso. Al cambiar de álbum, los tonos se mezclan gradualmente y las olas siguen moviéndose.

<h2 id="galeria" align="center"><picture><source media="(prefers-reduced-motion: reduce)" srcset="./docs/media/titulos/galeria.png"><img src="./docs/media/titulos/galeria.gif" alt="Galería de la interfaz" width="296" height="37"></picture></h2>

| Música | Letra | Artista |
| :---: | :---: | :---: |
| <img src="./docs/media/musica.png" alt="Captura de Música en la segunda ESP32 con portada, progreso y controles táctiles" width="255"> | <img src="./docs/media/letra.png" alt="Captura de Letra en la segunda ESP32 con el verso actual resaltado" width="255"> | <img src="./docs/media/artista.png" alt="Captura de Artista en la segunda ESP32 con géneros y biografía" width="255"> |

*Capturas a 320 × 480 tomadas del búfer gráfico que la segunda ESP32 dibuja y envía a la pantalla. Las portadas, los artistas y la letra son datos de prueba para la galería pública.*

<h2 id="como-funciona-por-dentro" align="center"><picture><source media="(prefers-reduced-motion: reduce)" srcset="./docs/media/titulos/como-funciona-por-dentro.png"><img src="./docs/media/titulos/como-funciona-por-dentro.gif" alt="Cómo funciona por dentro" width="379" height="44"></picture></h2>

<p align="center"><picture><source media="(prefers-reduced-motion: reduce)" srcset="./docs/media/transicion.png"><img src="./docs/media/transicion.gif" width="320" alt="Secuencia capturada en la ESP32. Cambian la portada y los tonos de los controles mientras las olas se siguen moviendo"></picture></p>

El GIF reúne fotogramas capturados de la segunda ESP32 durante una transición con portadas de prueba. El firmware mezcla los tonos durante unos 1,25 segundos y conserva el movimiento de las olas.

```mermaid
flowchart LR
    A["Celular o computador con Spotify"] --> B["Spotify Web API"]
    C["Tarea de red en ESP32"] <-->|"Estado de reproducción y comandos"| B
    C --> D["Descarga de portada"]
    C <-->|"Letra de la pista"| E["LRCLIB"]
    C <-->|"Biografía opcional"| F["Last.fm"]
    C --> G["Interfaz táctil de 320 × 480"]
    D --> G
```

La placa consulta la cuenta autorizada por internet. El teléfono puede estar en otra red y el computador puede estar apagado. El audio sigue en el dispositivo que está reproduciendo Spotify y la ESP32 muestra su estado. Los controles envían órdenes a ese dispositivo. [Control de reproducción de Spotify](https://developer.spotify.com/personal/documentation/web-api/tutorials/control-playback)

El firmware separa la tarea de red de la interfaz. Primero actualiza los datos de la pista, después descarga la portada y finalmente solicita la letra. La pantalla estima el avance entre consultas y renderiza el fondo por franjas para usar menos memoria.

| Archivo | Contenido |
| --- | --- |
| `spotify_esp32/spotify_esp32.ino` | Pantallas, gestos, controles, paleta y animaciones. |
| `spotify_esp32/PlayerNetwork.cpp` y `.h` | Sesión de Spotify, comandos, cuota y descargas. |
| `spotify_esp32/LGFX_ESP32_3248S035C.h` | Configuración de pantalla, táctil y retroiluminación. |
| `spotify_esp32/get_refresh_token.py` | Autorización OAuth inicial desde el computador. |
| `spotify_esp32/secrets.example.h` | Plantilla para la configuración local. |
| `docs/generar_vistas.py` | Generador de una simulación del diseño con datos ficticios. |

<h2 id="placa-y-conexiones" align="center"><picture><source media="(prefers-reduced-motion: reduce)" srcset="./docs/media/titulos/placa-y-conexiones.png"><img src="./docs/media/titulos/placa-y-conexiones.gif" alt="Placa y conexiones" width="271" height="44"></picture></h2>

| Pieza | Configuración |
| --- | --- |
| Placa probada | Sunton / Jingcai ESP32-3248S035C con ESP32-32E y 4 MB de flash |
| Pantalla | TFT de 3,5 pulgadas, ST7796, 320 × 480 en vertical |
| Táctil | GT911 capacitivo por I²C |
| Red | Wi‑Fi del ESP32 con salida a internet |
| Carga del firmware | USB con cable de datos |

El perfil configura la TFT por SPI con SCLK 14, MOSI 13, MISO 12, CS 15 y DC 2. La retroiluminación usa GPIO 27. El GT911 usa SDA 33, SCL 32 y reset 25. Otra placa o revisión puede requerir adaptar el perfil de pines.

<h2 id="instalacion" align="center"><picture><source media="(prefers-reduced-motion: reduce)" srcset="./docs/media/titulos/instalacion.png"><img src="./docs/media/titulos/instalacion.gif" alt="Instalación y configuración" width="383" height="44"></picture></h2>

1. Instala **Arduino IDE**, el paquete **esp32 de Espressif Systems**, y las bibliotecas **LovyanGFX** y **ArduinoJson 7**. Selecciona **ESP32 Dev Module**, **4 MB de flash** y el puerto USB de tu placa.
2. Crea tu aplicación en el [panel de desarrolladores de Spotify](https://developer.spotify.com/dashboard). Registra exactamente la dirección de retorno `http://127.0.0.1:8888/callback`. Autoriza la misma cuenta que usarás para reproducir música. Consulta los requisitos de la cuenta y permisos en el [flujo de autorización](https://developer.spotify.com/personal/documentation/web-api/concepts/authorization-code-flow).
3. Con Python, ejecuta `python -m pip install requests` y luego `python spotify_esp32/get_refresh_token.py` desde la raíz. Ingresa tus propios datos de la aplicación y autoriza Spotify en el navegador.
4. Copia `spotify_esp32/secrets.example.h` como `spotify_esp32/secrets.h`. Rellena tu red Wi‑Fi, Client ID, Client Secret y refresh token. La clave de Last.fm es opcional. Git ignora `secrets.h`.
5. Abre `spotify_esp32/spotify_esp32.ino` en Arduino IDE y carga el sketch. Con el monitor serie a **115200 baudios**, comprueba la conexión Wi‑Fi. Reproduce música desde la cuenta que autorizaste.

<h2 id="notas-de-uso" align="center"><picture><source media="(prefers-reduced-motion: reduce)" srcset="./docs/media/titulos/notas-de-uso.png"><img src="./docs/media/titulos/notas-de-uso.gif" alt="Notas de uso" width="194" height="37"></picture></h2>

- **Cambio de canción desde el celular.** Durante la reproducción, el firmware programa una consulta cada 6 segundos aproximadamente. En pausa o inactivo, cada 15. La latencia de red y la descarga pueden añadir tiempo.
- **Spotify en espera.** Si Spotify devuelve un 429, la placa muestra el tiempo restante y espera el plazo indicado antes de volver a consultar. [Cuotas y límites de Spotify](https://developer.spotify.com/personal/documentation/web-api/concepts/rate-limits-personal)
- **Disponibilidad de letras y biografías.** Depende de que la pista o el artista estén disponibles en [LRCLIB](https://lrclib.net/docs) y [Last.fm](https://www.last.fm/api).
- **Configuración privada.** Usa tus propias credenciales y mantén local tanto `secrets.h` como los binarios que compiles con él.
- **Simular la interfaz sin la placa.** Instala Pillow con `python -m pip install pillow` y ejecuta `python docs/generar_vistas.py` desde la raíz. Las vistas simuladas se guardan en `docs/simulacion/`.

Proyecto personal de **Juan Diego**. El sticker de Dot pertenece a sus proyectos de electrónica y software. [Perfil en GitHub](https://github.com/ususa)
