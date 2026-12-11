# Crypto Ticker – ESP32 con pantalla redonda táctil

Muestra el precio y la variación de 24 h de **3 criptomonedas configurables**, con un menú táctil para elegir las monedas, la divisa y la **red WiFi**.

Pensado para placas con pantalla **GC9A01 (240×240, 1.28")** y táctil **CST816S**:

| Placa | Entorno PlatformIO |
|---|---|
| ESP32-2424S012 (ESP32-C3, la común de AliExpress) | `esp32c3_2424S012` |
| Waveshare ESP32-S3-Touch-LCD-1.28 | `waveshare_s3_128` |

¿Tienes otra placa? Cambia los pines en `src/board.h`.

## Instalar sin compilar (ESP32-2424S012)

1. Descarga `crypto-ticker-esp32-2424S012.bin` desde **[Releases](../../releases/latest)**.
2. Abre **https://espressif.github.io/esptool-js/** en Chrome o Edge y conecta la placa por USB-C.
3. Pulsa **Connect** y elige el puerto (suele llamarse "USB JTAG/serial debug unit").
4. En *Flash Address* deja **0x0**, selecciona el `.bin` y pulsa **Program**.
5. Cuando termine, pulsa el botón **RST** de la placa.

Si no conecta, mantén pulsado **BOOT**, pulsa y suelta **RST**, suelta **BOOT** y vuelve a intentarlo.

Con esptool desde la terminal:

```
esptool.py --chip esp32c3 write_flash 0x0 crypto-ticker-esp32-2424S012.bin
```

> El `.bin` es una imagen completa: borra la configuración guardada (WiFi y monedas), así que la primera vez pedirá la red de nuevo.

## Compilar y subir (PlatformIO)

1. Instala VS Code y la extensión **PlatformIO IDE**.
2. Abre la carpeta `crypto-ticker`.
3. En la barra de PlatformIO elige el entorno de tu placa y pulsa **Upload**.
   O desde la terminal:

   ```powershell
   pio run -e esp32c3_2424S012 -t upload
   ```

Las librerías (LovyanGFX y ArduinoJson) se descargan solas.

### Con Arduino IDE

- Renombra `src/main.cpp` a `crypto-ticker.ino` y pon `board.h` en la misma carpeta.
- Instala **LovyanGFX** y **ArduinoJson** desde el gestor de librerías.
- Añade al principio del `.ino` (antes del `#include "board.h"`): `#define BOARD_ESP32_2424S012` (o `BOARD_WAVESHARE_S3_128`).
- En Herramientas: **Partition Scheme → Huge APP**, y **USB CDC On Boot → Enabled**.

## Cómo se usa

**Pantalla principal**
- Desliza a izquierda o derecha, o toca los lados, para cambiar de moneda.
- El aro exterior se llena en verde o rojo según la variación de 24 h (lleno = ±10 %).
- Para abrir **Ajustes**, toca el icono ☰ de arriba, desliza hacia abajo o mantén pulsado.

**Ajustes**
- **Monedas**: usa ◀ ▶ para elegir cada una de las 3 monedas y la divisa (USD, EUR, MXN, ARS, CLP, BRL o GBP). Pulsa **OK** para guardar.
- **WiFi**: busca las redes cercanas. Toca una red y escribe la clave:
  - ◀ ▶ cambian la letra (mantén pulsado para ir rápido); toca la letra o **+** para añadirla.
  - **abc / ABC / 123 / #+=** cambia el tipo de caracteres; **Borrar** quita el último.
  - **Unir** conecta. Si la conexión funciona, la red se guarda.
- **Config. desde movil** (primera opción de la lista): el ticker crea la red `CryptoTicker`. Conéctate a ella con el móvil, abre `192.168.4.1` y escribe la red y la clave con el teclado del teléfono. Es más cómodo para claves largas.
- **Auto-rotar**: cambia de moneda sola cada 8 s.
- **Actualizar**: cada cuánto se piden los precios. Tócalo para ir cambiando entre 30 s, 1, 2, 5, 10 y 15 min (por defecto 1 min). Si una petición falla, reintenta a los 15 s.

Todo se guarda en la memoria flash, así que se conserva aunque se apague el ticker. La primera vez que arranca, abre directamente la lista de redes.

## Personalizar

En `src/main.cpp`:
- `COINS[]`: monedas disponibles. Usa el *id* de CoinGecko, que aparece en la URL de cada moneda: `coingecko.com/es/monedas/<id>`.
- `FIATS[]`: divisas disponibles.
- `REFRESH_OPTS_S[]`: intervalos de actualización que se ofrecen en Ajustes. No bajes de 30 s, porque la API gratuita tiene límite de peticiones.
- `LCD_ROTATION` en `board.h`: si la imagen sale girada.

## Problemas comunes

- **Pantalla en blanco o negra**: revisa los pines de `board.h`. En algunas placas hay que cambiar `invert` a `false`.
- **Colores raros**: cambia `rgb_order` en `board.h`.
- **El táctil no responde o responde en otro sitio**: revisa los pines `TP_*` y que `offset_rotation` del táctil coincida con el de la pantalla.
- **"Sin WiFi" o precios en `--`**: abre el monitor serie (115200) para ver el error HTTP. Un código 429 significa que se superó el límite de la API.
