# Auditoría de seguridad — Chatbot Laravel WhatsApp (Prime T)

**Fecha:** 28/10/2026  
**Alcance:** Aplicación Laravel en `C:\proyect\chatbot-laravel-whatsapp` (Laravel 12.52.0, PHP 8.5.12)  
**Método:** Revisión de código y configuración + análisis de dependencias (`composer audit`, `pnpm audit`) + pruebas no autenticadas contra `http://localhost:8000` + revisión de base de datos, logs, Git y ACLs de Windows.  
**Limitación:** No se probaron flujos autenticados (no se dispone de la contraseña del admin), ni infraestructura de producción, ni la configuración de las cuentas de Meta/Groq. No es un pentest completo.

---

## 1. Veredicto

**No, tal como está hoy no lo consideraría suficientemente seguro para producción.**

Como aplicación en desarrollo local tiene una base bastante razonable: autenticación, CSRF, control de roles, rate limiting, verificación HMAC de webhooks, escapado de salida y uso correcto del ORM. No encontré inyección SQL, XSS evidente en las vistas revisadas ni bypass de autenticación directo.

Pero hay **4 bloqueadores principales** antes de exponerla a Internet:

1. **Dependencias vulnerables:** 47 avisos de seguridad, incluido un CVE crítico de Laravel, un ReDoS alto de Symfony y varios de Guzzle.
2. **Configuración de producción insegura:** `APP_ENV=local`, `APP_DEBUG=true`, cookies sin `Secure`, correo en modo `log` y logs con nivel `debug`.
3. **Gestión de secretos y logs:** `.env` y logs legibles por cualquier usuario local, un token de WhatsApp de cliente escrito en el log, y una cadena que permite a un usuario local tomar la cuenta del admin vía reset de contraseña.
4. **Aislamiento multi-tenant inexistente (condicional):** si vas a dar acceso a cada empresa cliente, cualquier admin puede ver y modificar todas las instancias, mensajes y tokens. Si es un back-office único de agencia, no aplica hoy, pero es una decisión de arquitectura que hay que tomar ya.

Con las correcciones **P0 y P1** de este informe, el nivel sube bastante. Para un SaaS pequeño puede ser aceptable; para clientes enterprise faltarían 2FA, auditoría, pruebas de seguridad y un pentest externo.

---

## 2. Resumen de hallazgos

| ID | Severidad | Hallazgo | Evidencia principal |
|---|---|---|---|
| P0-01 | **Crítico** | 47 dependencias con avisos; Laravel 12.52.0 afectado por CVE crítico; Symfony 7.4.5 con ReDoS | `composer audit`, versiones instaladas |
| P0-02 | **Crítico** | Configuración de producción insegura (`APP_DEBUG=true`, cookies sin `Secure`, mail en `log`, URL `http://localhost`) | `.env:2,4,5,21,31,50`, `php artisan about`, `Set-Cookie` |
| P0-03 | **Crítico** | Cadena de toma de control local: `.env`/logs legibles + reset de contraseña en log + JWT secret legible | ACL de `.env` y log, `MAIL_MAILER=log`, `storage/logs/laravel.log:5297` |
| P0-04 | **Crítico condicional** | Sin aislamiento multi-tenant: cualquier admin accede a todas las instancias/nodos/mensajes | `InstanciaController`, `ChatbotController`, `routes/web.php` |
| P1-01 | **Alto** | Sin 2FA ni auditoría de acciones del admin | No hay paquete 2FA, no hay tabla/eventos de auditoría |
| P1-02 | **Alto** | `META_APP_SECRET` con formato no estándar; webhooks reales rechazados por firma | `.env:73-74`, warnings de firma en `laravel.log` |
| P1-03 | **Alto** | El token de onboarding se envía a un servicio QR de terceros | `MetaOnboardingController.php:39` |
| P1-04 | **Alto** | Onboarding: `waba_id`/`phone_number_id` sin validar antes de llamar a Graph; fallback al número de la plataforma | `MetaOnboardingController.php:145-286,275-281` |
| P1-05 | **Alto** | Logs con PII y un token de acceso de cliente; sin rotación | `storage/logs/laravel.log` (1.6 MB, línea 5297) |
| P1-06 | **Alto** | PostgreSQL: usuario `postgres` superusuario y contraseña débil; listener en `0.0.0.0` | `.env:27-28`, `pg_user`, `pg_hba.conf` |
| P1-07 | **Alto** | Medios de WhatsApp en disco público (`/storage`) | `WhatsAppService.php:366-381`, junction `public/storage` |
| P1-08 | **Alto** | Sin `TrustProxies`/`TrustHosts`: rate limit por IP, HTTPS y Host header mal resueltos en producción | `bootstrap/app.php:14-18` |
| P1-09 | **Alto** | `generarDemo` borra todos los nodos globales, no solo los de la demo | `InstanciaController.php:134-141` |
| P1-10 | **Alto** | Sin pruebas de seguridad, CI de dependencias ni escaneo de secretos | `tests/` solo ejemplos; sin `.github/` |
| P1-11 | **Alto** | Entorno de ejecución de desarrollo (`php artisan serve` + XAMPP) | Línea de comandos del proceso PHP |
| P2-01 | Medio | CSP mínima: solo `frame-ancestors`; no mitiga XSS | `SecurityHeadersMiddleware.php:33` |
| P2-02 | Medio | Sesión de 24 h y JWT de 24 h con refresh de 14 días | `.env:31,80-85` |
| P2-03 | Medio | Onboarding completa por GET y acepta `access_token` directo del request | `MetaOnboardingController.php:88-98,150` |
| P2-04 | Medio | Deduplicación de webhooks no atómica; posible procesamiento duplicado | `whatsappController.php:102-106,139-144` |
| P2-05 | Medio | Fugas menores de información en errores 4xx de API | `bootstrap/app.php:51-56` |
| P2-06 | Medio | Descarga de media sigue redirecciones sin revalidar el host final | `WhatsAppService.php:328-331` |
| P2-07 | Medio | `WHATSAPP_VERIFY_TOKEN` predecible; CORS incluye `localhost` | `.env:69-70`, `config/cors.php` |
| P2-08 | Medio | `php.ini`: `display_errors=On`, `expose_php=On`, `session.use_strict_mode=Off` | `php -i` |
| P2-09 | Medio | Token de WhatsApp histórico en repositorio público de GitHub (ya expirado) | Commit `fdf30a5`, `MensajeController.php:11` |
| P2-10 | Medio | `.env`/logs con ACL heredada de Windows demasiado permisiva | `Get-Acl .env`, `Get-Acl storage\logs\laravel.log` |
| P3-01 | Bajo | `X-XSS-Protection` obsoleto | `SecurityHeadersMiddleware.php:30` |
| P3-02 | Bajo | `laravel/tinker` en `require` de producción | `composer.json:12` |
| P3-03 | Bajo | `.gitignore` no cubre `.env.*` ni `*.sqlite` | `.gitignore` |
| P3-04 | Bajo | `/up` público; sin información sensible, pero no necesario | `bootstrap/app.php:12` |
| P3-05 | Bajo | Log único sin rotación | `.env:18-19`, `storage/logs` |
| P3-06 | Bajo | `APP_DEBUG=true` en `.env.example` | `.env.example:4` |

---

## 3. Lo que está bien (y conviene conservar)

- **Webhook de WhatsApp bien implementado:** verificación HMAC sobre el cuerpo crudo, `hash_equals`, fail-closed si falta el secreto, rechazo de firmas inválidas y deduplicación por `message_id`. Es uno de los puntos más sólidos del proyecto.
- **Autenticación y autorización:** rutas de administración protegidas con `auth` + `role:admin`; API con JWT; sin registro abierto; `role_id` fuera de `$fillable` para evitar mass assignment; `Instancia::access_token` oculto y cifrado con `APP_KEY`.
- **CSRF y rate limiting:** rutas web con CSRF (probado: `419` sin token); login API limitado a 5/min; webhooks con throttle; endpoints de IA y envío con `auth:api` + verificación de admin.
- **Contraseñas:** bcrypt con coste 12; la contraseña del admin no coincide con una lista corta de contraseñas comunes (no se hizo fuerza bruta).
- **Inyección SQL:** no encontré SQLi. El único `whereRaw` usa bindings y el `orderByRaw` es una constante.
- **XSS:** Blade escapa por defecto; no hay `{!! !!}` en las vistas revisadas. El chat y el onboarding usan una función `escapeHtml` correcta (incluye comillas). No encontré un XSS almacenado explotable en los flujos revisados.
- **Medios:** `mediaId` validado por regex, host limitado a CDNs de Meta, MIME whitelist y límite de 25 MB.
- **Cabeceras:** `X-Frame-Options`, `X-Content-Type-Options`, `Referrer-Policy`, `Permissions-Policy`, HSTS y eliminación de `X-Powered-By`.
- **Exposición:** `.env`, `.git`, `composer.json`, `vendor`, `storage/logs`, `telescope` y `horizon` devuelven 404/403; no hay directory listing; no hay source maps en `public/build`.
- **CORS:** orígenes específicos, sin `*` con credenciales.
- **Dependencias JS:** `pnpm audit` sin vulnerabilidades conocidas.
- **Base de datos:** `pg_hba.conf` solo permite `127.0.0.1`/`::1`, así que el listener en `0.0.0.0` no está expuesto remotamente hoy.
- **Git:** `.env` está ignorado y no aparece en el historial; `.env.example` no contiene secretos.
- **Baseline DAST:** las 11 pruebas no autenticadas ejecutadas (auth de API, HMAC, CSRF, JWT `alg:none`, CORS, headers, rutas sensibles, errores) pasaron.

---

## 4. Hallazgos críticos (P0)

### P0-01 — Dependencias vulnerables (47 avisos, incluido un crítico)

**Evidencia**

```
Laravel Framework 12.52.0
Guzzle 7.10.0
guzzlehttp/psr7 2.8.0
symfony/http-foundation 7.4.5
symfony/http-kernel 7.4.5
league/commonmark 2.8.0
php-open-source-saver/jwt-auth 2.8.0
laravel/sanctum 4.3.1
```

`composer audit` reporta **47 avisos**: 1 crítico, 15 altos, 24 medios, 6 bajos y 1 sin severidad. Los más relevantes:

- **Crítico — Laravel CVE-2026-114509:** bypass de autenticación en `TokenGuard` mediante credenciales API no string. Afecta `< 12.68.0`. Tu guard `api` es JWT, por lo que la explotación directa no está confirmada, pero el framework está afectado y hay que actualizar.
- **Alto — Symfony CVE-2026-108082:** ReDoS en `HeaderUtils::split()` alcanzable mediante la cabecera `Cache-Control`. Es remotely triggerable contra rutas que procesen esa cabecera. Afecta `< 7.4.19`.
- **Alto — Guzzle CVE-2026-69246:** un host no canónico puede saltarse comprobaciones basadas en host. Relevante porque la app usa Guzzle para Graph API, Groq y descarga de media. Afecta `< 7.15.1`.
- **Alto — Symfony http-kernel CVE-2026-45075:** `HEAD` puede saltarse filtros `methods: ['GET']` en atributos `#[IsGranted]`/`#[IsCsrfTokenValid]`. No usas esos atributos, pero actualiza.
- **Alto — Symfony mime/mailer:** inyección de cabeceras/SMTP por CRLF. Relevante para el flujo de reset de contraseña.
- **Altos — league/commonmark:** varias denegaciones de servicio y un bypass de XSS en extensiones. Laravel lo usa para Markdown de correos; actualiza.
- **Medios — Guzzle/psr7:** cookies, redirecciones, `Proxy-Authorization`, CRLF y confusión de host. Actualiza.
- **Medio — Laravel CVE-2026-114508:** inclusión de relaciones puede provocar destrucción no autorizada de datos.
- **Bajo — Laravel CVE-2026-102279:** XSS en la página de debug. Hoy `APP_DEBUG=true`, así que este sí es relevante en tu entorno actual.

**Impacto:** dependiendo de la ruta, un atacante podría causar DoS, inyectar cabeceras, saltarse comprobaciones de host o aprovechar un bypass del framework. Aunque no confirmé explotabilidad de cada CVE en tu código, el coste de actualizar es bajo y el riesgo de no hacerlo es alto.

**Remediación**

```bash
composer update --with-all-dependencies
composer audit
php artisan test
```

Verifica que queden como mínimo:

- `laravel/framework >= 12.68.0` (idealmente el último 12.x)
- `guzzlehttp/guzzle >= 7.15.1`
- `guzzlehttp/psr7 >= 2.12.3`
- `symfony/http-foundation >= 7.4.19`
- `symfony/http-kernel >= 7.4.12`
- `league/commonmark >= 2.10.2`
- `php-open-source-saver/jwt-auth >= 2.9.3`
- `laravel/sanctum >= 4.3.3`

No saltes a Laravel 13 sin pruebas: primero corrige dentro de 12.x. Añade `composer audit` y `pnpm audit` a CI para que falle el pipeline si aparece un aviso.

---

### P0-02 — Configuración de producción insegura

**Evidencia**

- `.env:2` → `APP_ENV=local`
- `.env:4` → `APP_DEBUG=true`
- `.env:5` → `APP_URL=http://localhost`
- `.env:21` → `LOG_LEVEL=debug`
- `.env:31` → `SESSION_LIFETIME=1440`
- `.env:50` → `MAIL_MAILER=log`
- No existe `SESSION_SECURE_COOKIE`; la cookie de sesión se emite sin `Secure` (verificado con `curl -D -`).
- `php artisan about` confirma: `Environment: local`, `Debug Mode: ENABLED`.

**Impacto**

Si despliegas este `.env` tal cual:

- Cualquier error web puede mostrar la página de debug de Laravel/Ignition con stack trace y variables de entorno. Además, `APP_DEBUG=true` habilita el CVE de XSS en la página de debug.
- La cookie de sesión viaja por HTTP y puede ser interceptada. `XSRF-TOKEN` también.
- `MAIL_MAILER=log` escribe los enlaces/tokens de reset de contraseña en `storage/logs/laravel.log`. Combinado con los permisos actuales del log, es una cadena de takeover (ver P0-03).
- `APP_URL=http://localhost` genera enlaces de reset y QR incorrectos en producción.
- `LOG_LEVEL=debug` guarda demasiada información (PII, cuerpos de error de Groq/Meta).

**Remediación**

Para producción, como mínimo:

```dotenv
APP_ENV=production
APP_DEBUG=false
APP_URL=https://app.tudominio.com
LOG_LEVEL=warning
LOG_STACK=daily
LOG_DAILY_DAYS=14

SESSION_DRIVER=database
SESSION_LIFETIME=120
SESSION_ENCRYPT=true
SESSION_SECURE_COOKIE=true
SESSION_HTTP_ONLY=true
SESSION_SAME_SITE=lax

MAIL_MAILER=smtp
MAIL_HOST=...
MAIL_PORT=587
MAIL_USERNAME=...
MAIL_PASSWORD=...
MAIL_ENCRYPTION=tls
MAIL_FROM_ADDRESS=no-reply@tudominio.com
```

Después:

```bash
php artisan config:clear
php artisan config:cache
php artisan route:cache
php artisan view:cache
```

Comprueba con `curl -D - https://app.tudominio.com/login` que la cookie tenga `Secure; HttpOnly; SameSite=Lax`.

---

### P0-03 — Cadena de toma de control local por secretos y logs

**Evidencia**

- `Get-Acl .env` muestra `BUILTIN\Usuarios: ReadAndExecute` y `NT AUTHORITY\Usuarios autentificados: Modify`. Cualquier usuario local puede leer y modificar `.env`.
- `Get-Acl storage\logs\laravel.log` tiene los mismos permisos.
- `storage/logs/laravel.log:5297` contiene un **token de acceso de WhatsApp de un cliente** en texto plano, dentro de un log de onboarding.
- `MAIL_MAILER=log` hace que los tokens de reset de contraseña se escriban en ese mismo log.
- `DB_PASSWORD` es débil; `JWT_SECRET` y `APP_KEY` están en `.env`; `postgres` es superusuario.
- El repo público de GitHub tiene un token histórico en `fdf30a5:app/Http/Controllers/MensajeController.php:11`. Lo verifiqué contra Graph API: **ya está inválido/expirado**, pero sigue en el historial.

**Impacto**

En un equipo compartido o servidor Windows con varios usuarios/RDP, un usuario local de baja privilegio puede:

1. Leer `.env` y quedarse con `APP_KEY`, `JWT_SECRET`, token de WhatsApp, clave de Groq y contraseña de PostgreSQL.
2. Con `JWT_SECRET`, firmar un JWT con `sub=1` y entrar a la API como admin (el guard `api` valida la firma; el rol se comprueba contra la BD y el usuario 1 es admin).
3. O pedir un reset de contraseña del admin, leer el token en `laravel.log` (porque el mailer es `log`) y cambiar la contraseña.
4. O conectarse a PostgreSQL como `postgres` (superusuario) y leer/modificar toda la base.

No es teórico: los permisos actuales lo permiten. En una máquina estrictamente personal el riesgo baja, pero en producción/servidor compartido es crítico.

**Remediación inmediata**

1. **Rota todos los secretos** que aparecen en `.env` y en logs: token de WhatsApp, `GROQ_API_KEY`, `META_APP_SECRET`, `JWT_SECRET`, contraseña de PostgreSQL, `WHATSAPP_VERIFY_TOKEN`. Si rotas `APP_KEY`, tendrás que descifrar y volver a cifrar los `access_token` de `instancias` (el mutator actual devuelve el ciphertext si falla el descifrado, así que los envíos fallarían).
2. **Purga el log** y rota el token del cliente que aparece en la línea 5297:

```powershell
Clear-Content storage\logs\laravel.log
```

3. **Restringe ACLs** (Windows, ajusta el usuario si el servidor web corre con otra cuenta):

```powershell
icacls .env /inheritance:r /grant:r "$env:USERNAME:(R,W)"
icacls storage\logs /inheritance:r /grant:r "$env:USERNAME:(OI)(CI)(R,W)"
```

En Linux:

```bash
chmod 600 .env
chmod 640 storage/logs/*.log
chown www-data:www-data .env storage/logs/*.log
```

4. **Cambia `MAIL_MAILER` a SMTP** en producción y borra los tokens de reset de los logs.
5. **Cambia la contraseña de PostgreSQL** y crea un rol dedicado sin superusuario (ver P1-06).
6. **Purga el token del historial de Git** (aunque esté expirado) con `git filter-repo` o BFG, fuerza el push y, si el repo es público, pide a GitHub que purgue las vistas cacheadas o recrea el repositorio. Añade `gitleaks` en pre-commit y CI.

---

### P0-04 — Sin aislamiento multi-tenant (crítico si vas a dar acceso a clientes)

**Evidencia**

- No existe `tenant_id`, `organization_id` ni `user_id` en `instancias`, `chatbot_nodes`, `mensajes` ni `user_contexts`.
- `InstanciaController@index` hace `Instancia::latest()->get()` (todas las empresas).
- `show`, `update`, `destroy`, `toggleBot`, `chatHistorial`, `enviarMensajeDirecto` y `testPrompt` usan `Instancia::findOrFail($id)` / `UserContext::where('instancia_id', ...)`, sin comprobar que la instancia pertenezca al usuario.
- `ChatbotController@show/updateNode/destroyNode/updateOption/deleteOption` usan `findOrFail($id)` global, sin comprobar la instancia.
- `whatsappController@enviarMensaje`, si no se pasa `instancia_id`, usa `Instancia::where('is_active', true)->first()`: puede enviar desde la primera instancia activa, que puede ser de otro cliente.
- Solo existe un rol `admin` y un usuario; hoy no hay clientes con login, así que **no es explotable todavía**. Pero si el modelo de negocio es “cada empresa cliente entra a su panel”, el diseño no está listo.

**Impacto**

Si mañana creas un usuario admin por empresa, cualquiera de ellos podrá:

- Ver todas las empresas, contactos, conversaciones y mensajes.
- Leer/actualizar/borrar instancias y nodos de otros.
- Enviar mensajes desde el WhatsApp de otra empresa.
- Ver o modificar los `access_token` de otras instancias (a través de la configuración de la instancia).

Eso es un IDOR horizontal crítico y, además, una fuga de datos entre clientes.

**Remediación**

Si el SaaS va a tener varios clientes con login:

1. Añade `tenant_id` a `users`, `instancias`, `chatbot_nodes`, `mensajes`, `user_contexts` y `options` (o deriva el tenant desde la instancia).
2. Añade un global scope por tenant y policies (`InstanciaPolicy`, `ChatbotNodePolicy`, `MensajePolicy`).
3. Cambia todos los `findOrFail($id)` por consultas scopeadas: `$tenant->instancias()->findOrFail($id)`.
4. Añade pruebas de IDOR con dos tenants: el usuario A no puede leer/editar/borrar nada del B.
5. Separa roles: `superadmin` (agencia) vs `admin` (cliente), con permisos distintos.

Si el modelo es **una sola agencia administrando varias empresas** y los clientes no tienen login, documenta que todos los admins son super-admins y limita la creación de cuentas. Aun así, aplica el principio de mínimo privilegio y auditoría.

---

## 5. Hallazgos altos (P1)

### P1-01 — Sin 2FA ni auditoría para el admin

Hoy hay una única cuenta admin (`supadmin@gmail.com`) que controla WhatsApp, tokens, prompts, IA y base de datos. No hay segundo factor ni registro de acciones. Si la contraseña o el correo se comprometen, el atacante puede enviar mensajes a clientes, cambiar prompts, borrar instancias y extraer conversaciones.

**Remediación:**

- Instala `laravel/fortify` o `pragmarx/google2fa-laravel`; exige 2FA al rol admin; guarda códigos de recuperación.
- Activa 2FA en la cuenta de correo del admin (Gmail).
- Crea una tabla `audit_logs` append-only y registra login/logout, creación/edición/borrado de instancias, generación de tokens, cambios de prompt, envíos manuales y onboarding. Incluye `user_id`, IP, user-agent, timestamp y diff redactado.
- Alerta por email/Slack ante logins desde IP nueva, fallos repetidos, cambios de token y errores de firma de webhook.

### P1-02 — `META_APP_SECRET` no parece el secreto real; webhooks fallando

`.env:73-74` tiene un valor con formato `meta_app_secret_` + 16 hex, no el formato típico de Meta (32 hex). En `laravel.log` hay rechazos `Firma X-Hub-Signature-256 no coincide` (27/10 19:05 y 19:12; algunos de hoy son de las pruebas). Si esos rechazos son de Meta y no de tus pruebas, la app no está procesando webhooks reales.

**Remediación:**

1. Copia el **App Secret** real desde Meta App Dashboard → App Settings → Basic.
2. Actualiza `META_APP_SECRET` y `WHATSAPP_APP_SECRET`; reinicia la cola y limpia caché de configuración.
3. Envía un evento real de prueba y confirma que no aparece “Firma no coincide”.
4. **No desactives la verificación HMAC** para “arreglarlo”. Si el secreto no coincide, el problema es la configuración, no la verificación.
5. Rota `WHATSAPP_VERIFY_TOKEN` a un valor aleatorio de 32+ caracteres y actualízalo en Meta.

### P1-03 — Token de onboarding enviado a un servicio QR de terceros

`MetaOnboardingController.php:39` genera:

```
https://api.qrserver.com/v1/create-qr-code/?...&data={url_de_onboarding}
```

La URL contiene el token de onboarding de 64 caracteres. Ese token es la capacidad para vincular un WhatsApp a la plataforma. Enviarlo a un tercero (aunque sea un servicio de QR) permite que sus logs/CDN lo vean. También añade dependencia externa y fuga por Referer.

**Remediación:** genera el QR localmente (`simplesoftwareio/simple-qrcode`, `bacon/bacon-qr-code` o una librería JS en el navegador). Elimina `api.qrserver.com` y no construyas la imagen con el token en una URL de terceros.

### P1-04 — Validación insuficiente en onboarding y fallback peligroso

- `MetaOnboardingController.php:145-286` usa `phone_number_id` y `waba_id` del request para construir URLs de Graph API antes de validarlos como numéricos (la validación de `phoneId` está recién en la línea 306).
- `waba_id` no se valida en absoluto. Un valor con `/`, `?`, `#` o `..` puede alterar la ruta/query de Graph API y hacer que el servidor use el token de la plataforma contra otro endpoint.
- `MetaOnboardingController.php:275-281`: si no se descubre un `phone_id`, usa `WHATSAPP_PHONE_NUMBER_ID` de la plataforma como fallback. Eso puede asignar el número de la plataforma a la instancia de un cliente y enviar mensajes desde el número equivocado.
- `updateOrCreate` no está en transacción; si falla la suscripción del webhook, queda estado parcial.
- La landing completa el onboarding por **GET** con `?code=` (`landing`, líneas 88-98), lo que permite completar una acción de estado por un GET.

**Remediación:**

- Valida `phone_number_id` y `waba_id` con `^[0-9]{5,30}$` **antes** de cualquier llamada a Graph.
- Elimina el fallback al número de la plataforma; si no se descubre un número, devuelve error y pide completar el flujo.
- Verifica que el token pertenece a tu app (`debug_token`) y que el número pertenece a la WABA, no solo que `GET /{phone_id}` funcione.
- Haz el onboarding en una transacción y registra auditoría.
- Quita la auto-completación por GET; usa POST con CSRF o un enlace firmado de un solo uso.
- No aceptes `access_token` crudo del request si puedes usar solo `code` OAuth; si lo necesitas para Embedded Signup, valida que el token sea de tu app.

### P1-05 — Logs con PII y un token de cliente

`storage/logs/laravel.log` pesa ~1.6 MB y contiene:

- Un token de acceso de WhatsApp en la línea 5297 (onboarding de un cliente).
- 181 referencias a teléfonos/mensajes/transcripciones (PII).
- Errores de Graph/Groq y trazas.

`AiService.php:144` registra la transcripción completa de audios; `whatsappController.php` registra teléfonos; el log de onboarding antiguo registraba el payload completo.

**Remediación:**

- Purga el log actual y rota el token del cliente que aparece en él.
- Elimina `Log::info` con transcripciones, teléfonos y cuerpos de mensajes; loguea solo IDs.
- `LOG_LEVEL=warning` y `LOG_STACK=daily` con retención de 14 días.
- En Linux, `chmod 640` y propietario `www-data`; en Windows, ACL restringida.
- Si envías logs a un SIEM, redacta PII antes de enviarlos.
- Considera una política de retención y borrado (GDPR/CCPA).

### P1-06 — PostgreSQL con superusuario y contraseña débil

`DB_USERNAME=postgres`, contraseña trivial, y `postgres` es superusuario (`usesuper = t`). `pg_hba.conf` solo permite localhost, así que el riesgo remoto está contenido, pero cualquier usuario local o cualquier RCE en la app tendría control total del servidor de base de datos (incluido `COPY ... FROM PROGRAM`).

**Remediación:**

```sql
CREATE ROLE prime_t_app LOGIN PASSWORD 'una-clave-larga-y-unica';
GRANT CONNECT ON DATABASE laravel_db TO prime_t_app;
GRANT USAGE ON SCHEMA public TO prime_t_app;
GRANT SELECT, INSERT, UPDATE, DELETE ON ALL TABLES IN SCHEMA public TO prime_t_app;
GRANT USAGE, SELECT ON ALL SEQUENCES IN SCHEMA public TO prime_t_app;
ALTER DEFAULT PRIVILEGES IN SCHEMA public
  GRANT SELECT, INSERT, UPDATE, DELETE ON TABLES TO prime_t_app;
ALTER DEFAULT PRIVILEGES IN SCHEMA public
  GRANT USAGE, SELECT ON SEQUENCES TO prime_t_app;
```

Actualiza `.env` con `DB_USERNAME=prime_t_app` y la nueva contraseña. En `postgresql.conf`, pon `listen_addresses = 'localhost'` y reinicia. Mantén `pg_hba.conf` solo local. Bloquea 5432 en el firewall.

### P1-07 — Medios de WhatsApp en disco público

`WhatsAppService.php:366-381` guarda imágenes, audios, videos y documentos en `storage/app/public/whatsapp_media` y devuelve `asset('storage/...')`. El junction `public/storage` los hace accesibles por URL. Aunque el nombre es aleatorio, la URL puede filtrarse por logs, Referer, capturas o backups; son datos personales de clientes.

**Remediación:** guarda en `storage/app/private/whatsapp_media` y sirve con un controlador autenticado + policy + URL firmada temporal. Añade `Content-Disposition: attachment` para documentos y `X-Robots-Tag: noindex`. Si mantienes el disco público, al menos añade retención y no indexación.

### P1-08 — Sin `TrustProxies` ni `TrustHosts`

`bootstrap/app.php:14-18` no configura proxies ni hosts confiables. En producción detrás de Cloudflare/Nginx:

- `$request->ip()` será la IP del proxy, así que el rate limit por IP se vuelve global (todos comparten el mismo cubo) y los logs no muestran la IP real.
- `$request->isSecure()` puede ser false aunque el cliente use HTTPS, y Laravel puede generar URLs `http://`.
- Un `Host` header manipulado puede afectar enlaces de reset de contraseña (Host header poisoning).

**Remediación (Laravel 11/12):**

```php
->withMiddleware(function (Middleware $middleware) {
    $middleware->trustProxies(at: [
        '127.0.0.1',
        '::1',
        // IPs/rangos de tu proxy/Cloudflare
    ]);
    $middleware->trustHosts(at: ['^app\.tudominio\.com$']);
})
```

Ajusta según tu infraestructura y verifica la documentación de tu versión. Fuerza `APP_URL=https://...` y redirige HTTP→HTTPS en el servidor web.

### P1-09 — `generarDemo` borra nodos globales

`InstanciaController.php:134-141`:

```php
$nodeIds = ChatbotNode::where('instancia_id', $instancia->id)
    ->orWhereNull('instancia_id')
    ->pluck('id');

if ($nodeIds->isNotEmpty()) {
    Option::whereIn('chatbot_node_id', $nodeIds)->delete();
    ChatbotNode::whereIn('id', $nodeIds)->delete();
}
```

El comentario dice “limpiar únicamente los nodos de esta instancia demo”, pero también borra todos los nodos globales (`orWhereNull`). Si otras empresas usan flujos globales, se quedan sin ellos. Es una pérdida de datos silenciosa.

**Remediación:** limita el borrado a `instancia_id = demo`, no toques los globales, y envuelve en transacción. Añade confirmación explícita y un backup antes.

### P1-10 — Sin pruebas de seguridad, CI de dependencias ni escaneo de secretos

`tests/` solo tiene los ejemplos de Laravel. No hay pruebas de autorización, HMAC, IDOR, rate limit ni mass assignment. No hay `.github/workflows`, Dependabot/Renovate, `gitleaks` ni `composer audit` en CI.

**Remediación:**

- Añade tests de feature para: 401 sin auth, 403 para no-admin, 419 sin CSRF, 403 con firma HMAC inválida, 200 con firma válida, onboarding single-use/expirado, IDOR entre tenants, JWT `alg:none` rechazado, `role_id` ignorado.
- CI mínimo: `composer audit`, `pnpm audit`, `php artisan test`, `vendor/bin/pint --test`, `phpstan`/Larastan, `gitleaks detect`.
- Ejecuta `security_pentest.py` y `script.py` contra staging (no producción) con un admin y un usuario no-admin de prueba.

### P1-11 — Entorno de ejecución de desarrollo

El proceso es `php -S 127.0.0.1:8000` con `artisan serve` sobre XAMPP. Es un servidor de desarrollo: no está pensado para producción, no tiene el mismo modelo de concurrencia/seguridad que Nginx/Apache + PHP-FPM y no aplica las reglas de servidor web que necesitas (denegar `.env`, `.git`, `vendor`, etc. fuera de `public/`).

**Remediación:** despliega con Nginx o Apache + PHP-FPM, document root en `public/`, HTTPS, `server_tokens off`, denegación de archivos ocultos, `try_files`, y `php artisan optimize` en el pipeline. XAMPP solo para desarrollo local.

---

## 6. Hallazgos medios (P2)

### P2-01 — CSP mínima

`SecurityHeadersMiddleware.php:33` solo envía `frame-ancestors 'self'`. No hay `default-src`, `script-src`, `object-src`, `base-uri` ni `form-action`. Si aparece un XSS, el navegador no tiene una segunda barrera.

**Remediación:** añade una CSP adaptada a tus CDNs (Google Fonts, Facebook SDK, `business.facebook.com`) y usa nonces/hashes para los 3 scripts inline. Como mínimo:

```
object-src 'none'; base-uri 'self'; form-action 'self'; frame-ancestors 'self';
```

y en producción `upgrade-insecure-requests`. Prueba en Report-Only antes de bloquear.

### P2-02 — Sesión/JWT demasiado largos

`SESSION_LIFETIME=1440` (24 h) y `JWT_TTL=1440` (24 h); refresh 14 días. Para un panel que controla WhatsApp y tokens, es una ventana larga si roban una cookie/token.

**Remediación:** sesión 120 min, JWT de acceso 15–60 min, refresh rotativo y revocación; reautenticación para acciones sensibles (cambiar tokens, borrar instancias).

### P2-03 — Onboarding por GET y `access_token` directo

`landing` completa el onboarding con `?code=` por GET, y `completar` acepta `access_token` del request. Es una acción de estado por GET y una vía para inyectar un token ajeno si se filtra el enlace de onboarding.

**Remediación:** completa solo por POST con CSRF o enlace firmado; prefiere `code` OAuth; valida que el token sea de tu app; mantén el token de onboarding de un solo uso y 3 h.

### P2-04 — Deduplicación de webhooks no atómica

`Cache::has()` + `Cache::put()` no es atómico; dos entregas concurrentes pueden procesar el mismo mensaje. Además, no hay índice único en `mensajes.whatsapp_id` (verifícalo en tus migraciones).

**Remediación:** usa `Cache::add()` (atómico) y añade un índice único en `whatsapp_id`; captura la excepción de duplicado.

### P2-05 — Fugas menores en errores 4xx de API

`bootstrap/app.php:51-56` devuelve `$e->getMessage()` para errores 4xx. Un `ModelNotFoundException` puede revelar el modelo y el ID (“No query results for model [App\Models\Instancia] 1”). No es crítico, pero es información útil para un atacante.

**Remediación:** para 4xx usa mensajes genéricos; loguea el detalle solo del lado servidor.

### P2-06 — Redirecciones en descarga de media

`WhatsAppService.php:328-331` valida el host inicial contra CDNs de Meta, pero Guzzle sigue redirecciones por defecto. Una URL de CDN que redirija a un host interno podría saltarse la allowlist (SSRF). El riesgo es bajo porque la URL viene de Meta, pero es defensa en profundidad.

**Remediación:** `allow_redirects => false` o revalida el host final; limita el tamaño antes de descargar si es posible.

### P2-07 — `WHATSAPP_VERIFY_TOKEN` predecible y CORS con localhost

El verify token es corto/predecible; el CORS incluye `http://localhost:8000`. En producción, rota el token a 32+ caracteres aleatorios y elimina `localhost` de `allowed_origins`.

### P2-08 — Endurecimiento de PHP

`php -i` muestra `display_errors=On`, `expose_php=On`, `session.use_strict_mode=Off`. Laravel maneja la mayoría de errores y la cookie de sesión es HttpOnly, pero en producción:

```ini
display_errors = Off
log_errors = On
expose_php = Off
session.cookie_httponly = 1
session.cookie_secure = 1
session.use_strict_mode = 1
```

### P2-09 — Token histórico en repositorio público

El commit `fdf30a5` incluye un token de WhatsApp en `app/Http/Controllers/MensajeController.php:11`. Verifiqué contra Graph API que **ya está expirado/inválido**, así que no es una fuga viva, pero sigue en el historial de un repo público (`github.com/cchura94/chatbot-laravel-whatsapp`). Cualquiera puede verlo y usarlo para ingeniería social o para entender tu infraestructura.

**Remediación:** purga el historial con `git filter-repo`/BFG, fuerza el push, y si el repo sigue público, pide a GitHub que purge las vistas cacheadas o recrea el repo. Añade `gitleaks` y GitHub Secret Scanning/Push Protection.

### P2-10 — ACL de `.env` y logs

Ya descrito en P0-03. En Windows, `BUILTIN\Usuarios` puede leer y `Authenticated Users` puede modificar. Restringe a la cuenta del servicio/web y a administradores. En Linux, `600`/`640`.

---

## 7. Hallazgos bajos (P3)

- `X-XSS-Protection` está obsoleto y puede introducir comportamientos no deseados; envía `0` o elimínalo.
- `laravel/tinker` está en `require`; muévelo a `require-dev` para no tenerlo en producción.
- `.gitignore` no cubre `.env.*` ni `*.sqlite`; añádelos.
- `/up` es público; no filtra nada, pero puedes restringirlo a la red interna.
- El log es un único archivo sin rotación; usa `daily`.
- `APP_DEBUG=true` en `.env.example` invita a copiarlo a producción; pon `false` y documenta.
- `CORS` incluye `localhost`; elimínalo en producción.
- `security_pentest.py` y `script.py` en la raíz del repo no se sirven por web (docroot `public/`), pero mantenlos fuera del deploy.
- `META_APP_ID`/`META_WABA_ID` tienen fallbacks hardcodeados; no son secretos, pero pueden provocar envíos accidentales. Mejor exígilos por `.env`.

---

## 8. Plan de acción priorizado

### Hoy (antes de exponer cualquier cosa)

1. **Rota secretos:** token de WhatsApp, `GROQ_API_KEY`, `META_APP_SECRET`, `JWT_SECRET`, contraseña de PostgreSQL, `WHATSAPP_VERIFY_TOKEN`. Si rotas `APP_KEY`, re-cifra los tokens de instancia.
2. **Actualiza dependencias:** `composer update --with-all-dependencies` + `composer audit`; ejecuta tests.
3. **Purga el log** con el token del cliente y rota ese token.
4. **Restringe ACL** de `.env` y `storage/logs`.
5. **Configura el App Secret real** de Meta y verifica un webhook real; no desactives HMAC.
6. **Deja de usar `php artisan serve`** para cualquier acceso externo; si necesitas demo remota, usa un túnel con autenticación y no expongas el panel.

### Esta semana

7. **`.env` de producción** con `APP_ENV=production`, `APP_DEBUG=false`, `APP_URL=https://`, `SESSION_SECURE_COOKIE=true`, `SESSION_ENCRYPT=true`, `SESSION_LIFETIME=120`, SMTP.
8. **2FA + audit log** para el admin; 2FA en el correo.
9. **Onboarding:** QR local, validación numérica de `waba_id`/`phone_id`, sin fallback al número de la plataforma, transacción y auditoría.
10. **Medios privados** con URLs firmadas; redacción de PII en logs.
11. **DB:** rol dedicado sin superusuario, contraseña fuerte, `listen_addresses=localhost`, firewall 5432.
12. **TrustProxies/TrustHosts** y prueba de rate limit detrás del proxy.
13. **`generarDemo`** solo borra nodos de la demo.
14. **CSP** con nonces/hashes y `X-XSS-Protection: 0`.

### Antes de lanzar

15. **Multi-tenant** (si aplica): `tenant_id`, global scopes, policies, tests de IDOR con dos tenants.
16. **CI de seguridad:** `composer audit`, `pnpm audit`, `gitleaks`, Larastan/PHPStan, tests, ZAP baseline contra staging.
17. **Despliegue:** Nginx/Apache + PHP-FPM, docroot `public/`, HTTPS, HSTS, WAF/rate limit en el edge, `fail2ban`, backups cifrados, monitorización/alertas.
18. **Pentest externo** antes de onboardear clientes reales.
19. **Cumplimiento:** política de privacidad, retención, DPA con Meta/Groq, derecho al olvido, cifrado en reposo, plan de respuesta a incidentes.

---

## 9. Checklist de producción

- [ ] `APP_ENV=production`
- [ ] `APP_DEBUG=false`
- [ ] `APP_URL=https://...`
- [ ] `APP_KEY` única de producción (no la de desarrollo)
- [ ] `JWT_SECRET` única de producción
- [ ] `SESSION_SECURE_COOKIE=true`, `SESSION_ENCRYPT=true`, `SESSION_LIFETIME=120`
- [ ] `MAIL_MAILER=smtp` (no `log`)
- [ ] `LOG_LEVEL=warning`, `LOG_STACK=daily`, retención definida
- [ ] `DB_USERNAME` dedicado, sin superusuario, contraseña fuerte
- [ ] `listen_addresses=localhost`, firewall 5432
- [ ] `composer audit` limpio; `pnpm audit` limpio
- [ ] `composer install --no-dev --optimize-autoloader`
- [ ] `php artisan config:cache`, `route:cache`, `view:cache`
- [ ] Docroot en `public/`; `.env`/`.git`/`vendor` inaccesibles
- [ ] HTTPS + HSTS; HTTP→HTTPS
- [ ] Cookies `Secure; HttpOnly; SameSite=Lax`
- [ ] 2FA para admin
- [ ] Audit log de acciones admin
- [ ] Rate limit por IP real (TrustProxies) y por cuenta
- [ ] Backup cifrado + restore probado
- [ ] Monitorización/alertas (500s, logins fallidos, firma de webhook, gasto IA)
- [ ] WAF/rate limit en el edge
- [ ] `gitleaks`/secret scanning en CI
- [ ] Tests de autorización/IDOR/HMAC/CSRF
- [ ] Política de privacidad y retención de datos

---

## 10. Qué no se auditó

- Flujos autenticados completos y pruebas de IDOR con dos usuarios reales (no se dispone de la contraseña del admin; solo hay un usuario admin y un rol admin).
- Infraestructura: Apache/Nginx, TLS, firewall, Windows Server, backups, monitorización.
- Configuración de las cuentas de Meta Business, Groq y Gmail.
- Explotación real de los CVEs y pruebas de DoS/carga.
- Revisión exhaustiva de todas las vistas Blade y todos los archivos JS (se revisaron los flujos críticos: chat, onboarding, blueprints).
- Cumplimiento legal/GDPR y contratos con subencargados.

---

## 11. Conclusión

La aplicación tiene una **base de seguridad de aplicación por encima de la media** para un proyecto Laravel en desarrollo: autenticación, roles, CSRF, HMAC, rate limiting, ORM, escapado y cifrado de tokens están bien encaminados. El problema no es una inyección clásica; es **operación, configuración, dependencias y gestión de secretos**.

**No la pongas en producción hoy.** Corrige P0-01 (dependencias), P0-02 (config), P0-03 (secretos/logs) y decide P0-04 (multi-tenant). Con P0+P1 resueltos, el riesgo baja de “no apto” a “aceptable para un SaaS pequeño con buenas prácticas”. Antes de clientes enterprise, añade 2FA, auditoría, CI de seguridad y un pentest externo.

Si quieres, puedo implementar las correcciones P0/P1 en una rama y dejarte los cambios revisables, empezando por el `.env` de producción, la actualización de dependencias y la limpieza de logs/ACLs.
