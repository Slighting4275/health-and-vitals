"""Google Health (Google Fit REST API) client, OAuth 2.0 authorization, and auto-sync worker."""

import html
import json
import logging
import os
import shutil
import subprocess  # nosec B404
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from dataclasses import dataclass
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from typing import Any, Protocol

from PySide6.QtCore import QObject, QThread, Signal

from .models import Reading

logger = logging.getLogger("health_vitals_google_health")

GOOGLE_AUTH_URL = "https://accounts.google.com/o/oauth2/v2/auth"
GOOGLE_TOKEN_URL = "https://oauth2.googleapis.com/token"  # nosec B105
GOOGLE_USERINFO_URL = "https://www.googleapis.com/oauth2/v3/userinfo"
GOOGLE_FIT_BASE_URL = "https://www.googleapis.com/fitness/v1/users/me"

FITNESS_SCOPES = [
    "https://www.googleapis.com/auth/fitness.blood_pressure.write",
    "https://www.googleapis.com/auth/fitness.blood_pressure.read",
    "https://www.googleapis.com/auth/fitness.heart_rate.write",
    "https://www.googleapis.com/auth/fitness.heart_rate.read",
    "https://www.googleapis.com/auth/userinfo.email",
]

DEFAULT_REDIRECT_URI = "http://127.0.0.1:8088/callback"
DEFAULT_ANDROID_LAN_IP = os.environ.get("HEALTH_BRIDGE_LAN_IP", "")
HEALTH_CONNECT_PORT = 8989
HEALTH_BRIDGE_COMPONENT = "org.healthvitals.bridge/.BridgeService"
BRIDGE_UNREACHABLE_MESSAGE = (
    "Health Connect bridge is not reachable. Connect your Android device via USB/Wi-Fi "
    "or authorize your Google account."
)
_BRIDGE_LOCK = threading.Lock()


def _http_probe_bridge(base_url: str, timeout: float) -> bool:
    """Return True if the Health Connect bridge responds with status=ok."""
    try:
        req = urllib.request.Request(f"{base_url}/", headers={"User-Agent": "HealthVitalsDesktop"})
        with urllib.request.urlopen(req, timeout=timeout) as resp:  # nosec B310
            data = json.loads(resp.read().decode("utf-8"))
            return data.get("status") == "ok"
    except (urllib.error.URLError, json.JSONDecodeError, OSError):
        return False


def _list_adb_devices(adb_path: str) -> list[str]:
    """Return authorized ADB device serials, prioritizing physical USB devices over emulators."""
    try:
        dev_check = subprocess.run(  # nosec B603
            [adb_path, "devices"], capture_output=True, text=True, timeout=5.0, check=False
        )
    except (subprocess.SubprocessError, OSError):
        return []

    serials: list[str] = []
    for line in dev_check.stdout.splitlines():
        if "\t" not in line:
            continue
        serial, state = (part.strip() for part in line.split("\t", 1))
        if state == "device":
            serials.append(serial)
        elif state in ("unauthorized", "offline"):
            logger.warning("ADB USB device %s is %s; check USB debugging authorization/cable.", serial, state)
    return sorted(serials, key=lambda s: s.startswith("emulator-"))


def _ensure_usb_bridge_for_device(
    adb_path: str,
    serial: str,
    port: int,
    timeout: float,
) -> tuple[bool, str]:
    """Forward port for one ADB device, probe localhost, and start BridgeService if stopped."""
    localhost_url = f"http://127.0.0.1:{port}"
    try:
        fwd = subprocess.run(  # nosec B603
            [adb_path, "-s", serial, "forward", f"tcp:{port}", f"tcp:{port}"],
            capture_output=True,
            text=True,
            timeout=3.0,
            check=False,
        )
    except (subprocess.SubprocessError, OSError):
        return False, ""

    if fwd.returncode != 0:
        logger.warning("adb forward failed for %s: %s", serial, (fwd.stderr or "").strip())
        return False, ""

    if _http_probe_bridge(localhost_url, timeout):
        return True, localhost_url

    try:
        start_res = subprocess.run(  # nosec B603
            [
                adb_path,
                "-s",
                serial,
                "shell",
                "am",
                "start-foreground-service",
                "-n",
                HEALTH_BRIDGE_COMPONENT,
            ],
            capture_output=True,
            text=True,
            timeout=5.0,
            check=False,
        )
        if start_res.returncode != 0:
            logger.warning(
                "Could not start %s on %s: %s",
                HEALTH_BRIDGE_COMPONENT,
                serial,
                (start_res.stderr or start_res.stdout or "").strip(),
            )
            return False, ""
        for _ in range(5):
            time.sleep(0.3)
            if _http_probe_bridge(localhost_url, timeout):
                return True, localhost_url
    except (subprocess.SubprocessError, OSError):
        pass

    return False, ""


def ensure_health_connect_bridge(
    lan_ip: str = DEFAULT_ANDROID_LAN_IP,
    port: int = HEALTH_CONNECT_PORT,
    timeout: float = 0.5,
) -> tuple[bool, str]:
    """Ensure the Android Direct Health Connect Bridge is reachable over USB (ADB) or Wi-Fi.

    Serialized via ``_BRIDGE_LOCK`` so concurrent UI probes and auto-sync workers do not
    collide on ``adb forward`` or service startup.

    Returns:
        (is_online, base_url)
    """
    localhost_url = f"http://127.0.0.1:{port}"
    with _BRIDGE_LOCK:
        adb_path = shutil.which("adb")
        serials = _list_adb_devices(adb_path) if adb_path else []

        if adb_path and serials:
            for serial in serials:
                ok, url = _ensure_usb_bridge_for_device(adb_path, serial, port, timeout)
                if ok:
                    return True, url
        elif _http_probe_bridge(localhost_url, timeout):
            return True, localhost_url

        if lan_ip:
            lan_url = f"http://{lan_ip}:{port}"
            if _http_probe_bridge(lan_url, timeout):
                return True, lan_url

        return False, ""


class GoogleHealthConfig:
    """Manages persistent Google Health OAuth 2.0 configuration on disk."""

    def __init__(self, config_path: Path | None = None):
        if config_path is None:
            config_dir = Path.home() / ".config" / "health-vitals"
            config_dir.mkdir(parents=True, exist_ok=True)
            self.config_path = config_dir / "google_health.json"
            # Copy settings saved under the old app name once; the original stays.
            legacy = Path.home() / ".config" / "health-vitals" / "google_health.json"
            if not self.config_path.exists() and legacy.is_file():
                shutil.copy2(legacy, self.config_path)
                self.config_path.chmod(0o600)
        else:
            self.config_path = config_path

        self.client_id: str = ""
        self.client_secret: str = ""
        self.access_token: str = ""
        self.refresh_token: str = ""
        self.expires_at: float = 0.0
        self.user_email: str = ""
        self.auto_sync_enabled: bool = True
        self.last_synced: str = ""
        self.load()

    def load(self):
        if not self.config_path.exists():
            return
        try:
            with open(self.config_path, encoding="utf-8") as f:
                data = json.load(f)
            self.client_id = data.get("client_id", "")
            self.client_secret = data.get("client_secret", "")
            self.access_token = data.get("access_token", "")
            self.refresh_token = data.get("refresh_token", "")
            self.expires_at = float(data.get("expires_at", 0.0))
            self.user_email = data.get("user_email", "")
            self.auto_sync_enabled = bool(data.get("auto_sync_enabled", True))
            self.last_synced = data.get("last_synced", "")
        except (OSError, json.JSONDecodeError, ValueError) as err:
            logger.warning("Could not read Google Health configuration: %s", err)
        if not self.is_configured():
            self.auto_discover_credentials()

    def save(self):
        try:
            self.config_path.parent.mkdir(parents=True, exist_ok=True)
            data = {
                "client_id": self.client_id,
                "client_secret": self.client_secret,
                "access_token": self.access_token,
                "refresh_token": self.refresh_token,
                "expires_at": self.expires_at,
                "user_email": self.user_email,
                "auto_sync_enabled": self.auto_sync_enabled,
                "last_synced": self.last_synced,
            }
            with open(self.config_path, "w", encoding="utf-8") as f:
                json.dump(data, f, indent=2)
        except OSError as err:
            logger.warning("Could not save Google Health configuration: %s", err)

    def is_configured(self) -> bool:
        return bool(self.client_id and self.client_secret)

    def is_authenticated(self) -> bool:
        return bool(self.access_token or self.refresh_token)

    def auto_discover_credentials(self) -> bool:
        """Scan ~/Downloads and configuration directory for any client_secret*.json files."""
        search_dirs = [Path.home() / "Downloads", self.config_path.parent]
        for sdir in search_dirs:
            if not sdir.exists():
                continue
            candidates = sorted(sdir.glob("*client_secret*.json"), key=lambda p: p.stat().st_mtime, reverse=True)
            for cand in candidates:
                try:
                    with open(cand, encoding="utf-8") as f:
                        data = json.load(f)
                    info = data.get("installed") or data.get("web")
                    if info and info.get("client_id") and info.get("client_secret"):
                        self.client_id = info["client_id"]
                        self.client_secret = info["client_secret"]
                        self.save()
                        logger.info("Discovered Google OAuth client config at %s", cand)
                        return True
                except (OSError, json.JSONDecodeError):
                    continue
        return False

    def clear_tokens(self):
        self.access_token = ""  # nosec B105
        self.refresh_token = ""  # nosec B105
        self.expires_at = 0.0
        self.user_email = ""
        self.save()


def oauth_callback_page(code: str | None, error: str | None) -> str:
    """Local page shown after Google redirects back. Error text is escaped."""
    if code:
        return (
            "<!DOCTYPE html><html><body style='font-family:-apple-system,BlinkMacSystemFont,sans-serif;"
            "background-color:#171A21;color:#ECEFF1;text-align:center;padding:60px 20px;'>"
            "<div style='max-width:500px;margin:auto;background:#232833;padding:30px;border-radius:12px;"
            "border:1px solid #333A48;'>"
            "<h2 style='color:#00E676;margin-top:0;'>✓ Google Health Connected!</h2>"
            "<p style='color:#B0BEC5;font-size:15px;line-height:1.5;'>"
            "Health & Vitals has been successfully authorized to sync your blood pressure and pulse readings.</p>"
            "<p style='color:#78909C;font-size:13px;'>You can close this tab and return to Health & Vitals.</p>"
            "</div></body></html>"
        )
    err_msg = html.escape(error or "Authorization code missing.")
    return (
        "<!DOCTYPE html><html><body style='font-family:sans-serif;background:#171A21;color:#FF5252;"
        "text-align:center;padding:50px;'><h2>Authentication Failed</h2>"
        f"<p>{err_msg}</p></body></html>"
    )


class _OAuthServer(HTTPServer):
    """Custom HTTPServer holding the OAuth callback slot."""

    def __init__(
        self,
        server_address: tuple[str, int],
        request_handler_class: type[BaseHTTPRequestHandler],
        on_code: Any,
    ):
        super().__init__(server_address, request_handler_class)
        self.callback_code_received: Any = on_code


class _OAuthHandler(BaseHTTPRequestHandler):
    """Internal HTTP handler for OAuth 2.0 authorization redirect."""

    def do_GET(self):  # pylint: disable=invalid-name
        query = urllib.parse.urlparse(self.path).query
        params = urllib.parse.parse_qs(query)
        code = params.get("code", [None])[0]
        error = params.get("error", [None])[0]

        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.end_headers()

        if code and isinstance(self.server, _OAuthServer) and self.server.callback_code_received:
            self.server.callback_code_received(code)
        self.wfile.write(oauth_callback_page(code, error).encode("utf-8"))

    def log_message(self, format: str, *args: Any):  # pylint: disable=redefined-builtin
        """Suppress default HTTP access logging to stderr."""


class OAuthCallbackWorker(QThread):
    """Background thread running a single-request local HTTP server for OAuth callbacks."""

    code_received = Signal(str)
    server_error = Signal(str)

    def __init__(self, port: int = 8088):
        super().__init__()
        self.port = port
        self.httpd: _OAuthServer | None = None
        self._is_stopped = False

    def run(self):
        try:
            self.httpd = _OAuthServer(("127.0.0.1", self.port), _OAuthHandler, self._on_code)
            self.httpd.timeout = 0.2
            while not self._is_stopped and not self.isInterruptionRequested():
                self.httpd.handle_request()
                if self._is_stopped or self.httpd.callback_code_received is None:
                    break
        except OSError as exc:
            if not self._is_stopped:
                self.server_error.emit(f"Could not bind OAuth local callback server on port {self.port}: {exc}")
        finally:
            if self.httpd:
                try:
                    self.httpd.server_close()
                except OSError:
                    pass
                self.httpd = None

    def _on_code(self, code: str):
        self.code_received.emit(code)

    def stop(self):
        self._is_stopped = True
        self.requestInterruption()
        if self.httpd:
            try:
                self.httpd.server_close()
            except OSError:
                pass

    def cancel(self):
        self.stop()


class BridgeTransport(Protocol):
    """Seam for discovering and posting readings to the Android Health Connect bridge."""

    def ensure_endpoint(self, timeout: float = 0.5) -> tuple[bool, str]:
        """Return (is_online, base_url)."""

    def post_blood_pressure(self, endpoint: str, reading: Reading) -> tuple[bool, str]:
        """POST a blood pressure reading to the bridge endpoint."""


class AndroidBridgeAdapter:
    """Production adapter talking to org.healthvitals.bridge over USB ADB or LAN HTTP."""

    def ensure_endpoint(self, timeout: float = 0.5) -> tuple[bool, str]:
        return ensure_health_connect_bridge(timeout=timeout)

    def post_blood_pressure(self, endpoint: str, reading: Reading) -> tuple[bool, str]:
        payload = {
            "systolic": float(reading.val1),
            "diastolic": float(reading.val2 or 0.0),
            "pulse": float(reading.val3 or 0.0),
            "timestamp": reading.timestamp.isoformat(),
        }
        req = urllib.request.Request(
            f"{endpoint}/sync",
            data=json.dumps(payload).encode("utf-8"),
            headers={"Content-Type": "application/json"},
            method="POST",
        )
        with urllib.request.urlopen(req, timeout=5.0) as resp:  # nosec B310
            res_data = json.loads(resp.read().decode("utf-8"))
        if res_data.get("success"):
            return True, "Successfully synced directly to Google Health Connect on Android!"
        err_msg = res_data.get("error", "Unknown error from Health Connect")
        return False, f"Health Connect sync failed: {err_msg}"


class HttpTransport(Protocol):
    """Seam for Google OAuth and Google Fit REST HTTP calls."""

    def request(
        self,
        url: str,
        *,
        method: str = "GET",
        headers: dict[str, str] | None = None,
        data: bytes | None = None,
        timeout: float = 12.0,
    ) -> tuple[int, str]:
        """Execute an HTTP request and return (status_code, body_text)."""


class UrllibHttpAdapter:
    """Production HTTP adapter backed by urllib.request."""

    def request(
        self,
        url: str,
        *,
        method: str = "GET",
        headers: dict[str, str] | None = None,
        data: bytes | None = None,
        timeout: float = 12.0,
    ) -> tuple[int, str]:
        req = urllib.request.Request(url, data=data, headers=headers or {}, method=method)
        try:
            with urllib.request.urlopen(req, timeout=timeout) as resp:  # nosec B310
                return resp.status, resp.read().decode("utf-8")
        except urllib.error.HTTPError as exc:
            return exc.code, exc.read().decode("utf-8", errors="replace")
        except (urllib.error.URLError, OSError) as exc:
            return 0, str(exc)


class GoogleHealthClient:
    """REST client for Google Fit Blood Pressure and Heart Rate synchronization."""

    def __init__(
        self,
        config: GoogleHealthConfig,
        bridge_transport: BridgeTransport | None = None,
        http_transport: HttpTransport | None = None,
    ):
        self.config = config
        self.bridge_transport: BridgeTransport = bridge_transport or AndroidBridgeAdapter()
        self.http_transport: HttpTransport = http_transport or UrllibHttpAdapter()

    def resolve_bridge(self, timeout: float = 0.4) -> tuple[bool, str]:
        """Resolve the Android Health Connect bridge endpoint via the configured adapter."""
        return self.bridge_transport.ensure_endpoint(timeout=timeout)

    def is_ready(self) -> bool:
        """Returns True if either the Health Connect Android Bridge is online or OAuth is authorized."""
        is_bridge, _ = self.resolve_bridge(timeout=0.4)
        return is_bridge or self.config.is_authenticated()

    def get_authorization_url(self, redirect_uri: str = DEFAULT_REDIRECT_URI) -> str:
        """Constructs standard Google OAuth 2.0 authorization URL."""
        params = {
            "client_id": self.config.client_id,
            "redirect_uri": redirect_uri,
            "response_type": "code",
            "scope": " ".join(FITNESS_SCOPES),
            "access_type": "offline",
            "prompt": "consent",
        }
        return f"{GOOGLE_AUTH_URL}?{urllib.parse.urlencode(params)}"

    def exchange_code_for_tokens(self, code: str, redirect_uri: str = DEFAULT_REDIRECT_URI) -> tuple[bool, str]:
        """Exchanges authorization code for access and refresh tokens."""
        if not self.config.client_id or not self.config.client_secret:
            return False, "Google Client ID and Client Secret are not configured."

        data = urllib.parse.urlencode({
            "code": code,
            "client_id": self.config.client_id,
            "client_secret": self.config.client_secret,
            "redirect_uri": redirect_uri,
            "grant_type": "authorization_code",
        }).encode("utf-8")

        status, body = self.http_transport.request(
            GOOGLE_TOKEN_URL,
            method="POST",
            headers={"Content-Type": "application/x-www-form-urlencoded"},
            data=data,
            timeout=12.0,
        )
        if status != 200:
            return False, f"Failed to exchange authorization token with Google: {body}"
        try:
            payload = json.loads(body)
        except json.JSONDecodeError as exc:
            return False, f"Failed to exchange authorization token with Google: {exc}"

        self.config.access_token = payload.get("access_token", "")
        if "refresh_token" in payload:
            self.config.refresh_token = payload["refresh_token"]
        expires_in = payload.get("expires_in", 3600)
        self.config.expires_at = time.time() + expires_in

        email = self._fetch_user_email()
        if email:
            self.config.user_email = email

        self.config.save()
        return True, "Successfully authorized with Google Health!"

    def refresh_access_token(self) -> bool:
        """Refreshes expired OAuth 2.0 access token using persistent refresh token."""
        if not self.config.refresh_token or not self.config.client_id or not self.config.client_secret:
            return False

        data = urllib.parse.urlencode({
            "client_id": self.config.client_id,
            "client_secret": self.config.client_secret,
            "refresh_token": self.config.refresh_token,
            "grant_type": "refresh_token",
        }).encode("utf-8")

        status, body = self.http_transport.request(
            GOOGLE_TOKEN_URL,
            method="POST",
            headers={"Content-Type": "application/x-www-form-urlencoded"},
            data=data,
            timeout=12.0,
        )
        if status != 200:
            return False
        try:
            payload = json.loads(body)
        except json.JSONDecodeError:
            return False
        self.config.access_token = payload.get("access_token", "")
        expires_in = payload.get("expires_in", 3600)
        self.config.expires_at = time.time() + expires_in
        self.config.save()
        return True

    def _ensure_valid_token(self) -> bool:
        if not self.config.access_token:
            return self.refresh_access_token()
        if time.time() >= (self.config.expires_at - 60):
            return self.refresh_access_token()
        return True

    def _fetch_user_email(self) -> str:
        status, body = self.http_transport.request(
            GOOGLE_USERINFO_URL,
            method="GET",
            headers={"Authorization": f"Bearer {self.config.access_token}"},
            timeout=8.0,
        )
        if status != 200:
            return ""
        try:
            info = json.loads(body)
        except json.JSONDecodeError:
            return ""
        return str(info.get("email", ""))

    def _send_authorized_request(
        self, url: str, data: dict[str, Any] | None = None, method: str = "GET"
    ) -> tuple[int, dict[str, Any] | str]:
        if not self._ensure_valid_token():
            return 401, "Authentication token expired and could not be refreshed."

        headers = {
            "Authorization": f"Bearer {self.config.access_token}",
            "Content-Type": "application/json;encoding=utf-8",
        }
        body_bytes = json.dumps(data).encode("utf-8") if data is not None else None
        status, res_body = self.http_transport.request(
            url,
            method=method,
            headers=headers,
            data=body_bytes,
            timeout=12.0,
        )
        if status == 0:
            return 0, res_body
        try:
            return status, json.loads(res_body)
        except json.JSONDecodeError:
            return status, res_body

    def ensure_data_source(self, data_type_name: str, stream_name: str) -> tuple[bool, str]:
        """Creates or registers a dedicated Google Fit data source for Health & Vitals."""
        fields: list[dict[str, Any]] = []
        if data_type_name == "com.google.blood_pressure":
            fields = [
                {"name": "systolic", "format": "floatPoint"},
                {"name": "diastolic", "format": "floatPoint"},
                {"name": "body_position", "format": "integer", "optional": True},
                {"name": "blood_pressure_measurement_location", "format": "integer", "optional": True},
            ]
        elif data_type_name == "com.google.heart_rate.bpm":
            fields = [{"name": "bpm", "format": "floatPoint"}]
        else:
            return False, f"Unsupported data type: {data_type_name}"

        payload = {
            "dataStreamName": stream_name,
            "type": "raw",
            "application": {"name": "Health & Vitals", "version": "3.12.11"},
            "dataType": {"name": data_type_name, "field": fields},
            "device": {
                "manufacturer": "Omron",
                "model": "BP7350",
                "type": "bloodPressureMonitor",
                "uid": "health-vitals-bp",
                "version": "1.0",
            },
        }

        code, resp = self._send_authorized_request(
            f"{GOOGLE_FIT_BASE_URL}/dataSources", data=payload, method="POST"
        )
        if code in (200, 201) and isinstance(resp, dict):
            return True, str(resp.get("dataStreamId", ""))
        if code == 409 and isinstance(resp, dict):
            # Already exists, fetch and locate
            return self._find_data_source_id(data_type_name, stream_name)
        return False, f"Failed to register data source ({code}): {resp}"

    def _find_data_source_id(self, data_type_name: str, stream_name: str) -> tuple[bool, str]:
        code, resp = self._send_authorized_request(
            f"{GOOGLE_FIT_BASE_URL}/dataSources?dataTypeName={data_type_name}", method="GET"
        )
        if code == 200 and isinstance(resp, dict):
            sources = resp.get("dataSource", [])
            for src in sources:
                if src.get("dataStreamName") == stream_name or src.get("dataType", {}).get("name") == data_type_name:
                    return True, str(src.get("dataStreamId", ""))
        return False, "Could not find registered data source ID."

    def sync_blood_pressure(
        self,
        reading: Reading,
        *,
        bridge_url: str | None = None,
    ) -> tuple[bool, str]:
        """Uploads a blood pressure and pulse measurement point to Google Health Connect."""
        if reading.reading_type != "blood_pressure":
            return False, "Reading is not a blood pressure measurement."

        # 1. Direct Health Connect on Android (via on-device Bridge over USB / Wi-Fi)
        if bridge_url is None:
            is_bridge, resolved_url = self.resolve_bridge(timeout=0.5)
        else:
            is_bridge, resolved_url = bool(bridge_url), bridge_url

        if is_bridge:
            try:
                ok, msg = self.bridge_transport.post_blood_pressure(resolved_url, reading)
                if ok:
                    self.config.last_synced = datetime.now(timezone.utc).astimezone().strftime("%Y-%m-%d %H:%M:%S")
                    self.config.save()
                return ok, msg
            except (urllib.error.URLError, json.JSONDecodeError, OSError) as exc:
                logger.warning("Error communicating with Health Connect bridge: %s", exc)
                if not self.config.is_authenticated():
                    return False, f"Health Connect bridge communication error: {exc}"

        # 2. Fall back to Google Fit REST API only if OAuth is configured/authenticated
        if not self.config.is_authenticated():
            return False, BRIDGE_UNREACHABLE_MESSAGE

        bp_ok, bp_source_id = self.ensure_data_source(
            "com.google.blood_pressure", "Health & Vitals Blood Pressure"
        )
        if not bp_ok:
            return False, bp_source_id

        # Timestamps in nanoseconds
        t_sec = reading.timestamp.timestamp()
        start_ns = int(t_sec * 1_000_000_000)
        end_ns = start_ns + 1_000_000_000  # 1-second interval

        bp_point = {
            "startTimeNanos": str(start_ns),
            "endTimeNanos": str(end_ns),
            "dataTypeName": "com.google.blood_pressure",
            "value": [
                {"fpVal": float(reading.val1)},
                {"fpVal": float(reading.val2 or 0.0)},
                {"intVal": 2},  # sitting
                {"intVal": 3},  # left upper arm
            ],
        }

        bp_dataset = {
            "dataSourceId": bp_source_id,
            "minStartTimeNs": str(start_ns),
            "maxEndTimeNs": str(end_ns),
            "point": [bp_point],
        }

        patch_url = f"{GOOGLE_FIT_BASE_URL}/dataSources/{urllib.parse.quote(bp_source_id)}/datasets/{start_ns}-{end_ns}"
        code, resp = self._send_authorized_request(patch_url, data=bp_dataset, method="PATCH")
        if code not in (200, 204):
            return False, f"Failed to upload blood pressure dataset ({code}): {resp}"

        # 2. Upload Pulse / Heart Rate if present
        if reading.val3 and reading.val3 > 0:
            hr_ok, hr_source_id = self.ensure_data_source(
                "com.google.heart_rate.bpm", "Health & Vitals Heart Rate"
            )
            if hr_ok:
                hr_point = {
                    "startTimeNanos": str(start_ns),
                    "endTimeNanos": str(end_ns),
                    "dataTypeName": "com.google.heart_rate.bpm",
                    "value": [{"fpVal": float(reading.val3)}],
                }
                hr_dataset = {
                    "dataSourceId": hr_source_id,
                    "minStartTimeNs": str(start_ns),
                    "maxEndTimeNs": str(end_ns),
                    "point": [hr_point],
                }
                hr_url = (
                    f"{GOOGLE_FIT_BASE_URL}/dataSources/{urllib.parse.quote(hr_source_id)}/datasets/{start_ns}-{end_ns}"
                )
                self._send_authorized_request(hr_url, data=hr_dataset, method="PATCH")

        self.config.last_synced = datetime.now(timezone.utc).astimezone().strftime("%Y-%m-%d %H:%M:%S")
        self.config.save()
        return True, "Successfully synced to Google Health (Google Fit)!"


class GoogleHealthSyncWorker(QThread):
    """Background worker for synchronizing a list of readings with Google Health."""

    sync_started = Signal(str)
    sync_progress = Signal(int, int)
    sync_finished = Signal(int, int, str)
    sync_error = Signal(str)

    def __init__(self, client: GoogleHealthClient, readings: list[Reading]):
        super().__init__()
        self.client = client
        self.readings = readings

    def cancel(self):
        """Cooperatively interrupt Google Health sync."""
        self.requestInterruption()

    def run(self):
        is_bridge, bridge_url = self.client.resolve_bridge(timeout=0.4)
        if not is_bridge and not self.client.config.is_authenticated():
            self.sync_error.emit(BRIDGE_UNREACHABLE_MESSAGE)
            return

        total = len(self.readings)
        self.sync_started.emit(f"Synchronizing {total} measurement(s) to Google Health...")

        success_count = 0
        error_count = 0
        last_error = ""
        cached_bridge_url = bridge_url if is_bridge else ""

        for idx, r in enumerate(self.readings):
            if self.isInterruptionRequested():
                break
            if r.reading_type == "blood_pressure":
                if cached_bridge_url:
                    ok, msg = self.client.sync_blood_pressure(r, bridge_url=cached_bridge_url)
                else:
                    ok, msg = self.client.sync_blood_pressure(r)
                if self.isInterruptionRequested():
                    break
                if ok:
                    success_count += 1
                else:
                    error_count += 1
                    last_error = msg
            if not self.isInterruptionRequested():
                self.sync_progress.emit(idx + 1, total)

        if not self.isInterruptionRequested():
            summary = f"Synced {success_count} reading(s) to Google Health."
            if error_count > 0:
                summary += f" ({error_count} failed: {last_error})"
            self.sync_finished.emit(success_count, error_count, summary)


class _BridgeProbeWorker(QThread):
    """Background worker that probes/starts the USB Health Connect bridge off the UI thread."""

    finished_probe = Signal(bool)

    def __init__(self, client: GoogleHealthClient, timeout: float = 0.4):
        super().__init__()
        self.client = client
        self.timeout = timeout

    def cancel(self):
        self.requestInterruption()

    def run(self):
        ok, _url = self.client.resolve_bridge(timeout=self.timeout)
        if not self.isInterruptionRequested():
            self.finished_probe.emit(ok)


@dataclass(frozen=True)
class GoogleHealthStatus:
    """Immutable UI-facing snapshot of Google Health connection state."""

    bridge_online: bool
    authenticated: bool
    user_email: str
    last_synced: str
    auto_sync_enabled: bool


class _OAuthExchangeWorker(QThread):
    """Exchanges an OAuth authorization code for tokens off the Qt UI thread."""

    finished_exchange = Signal(bool, str)

    def __init__(self, client: GoogleHealthClient, code: str):
        super().__init__()
        self.client = client
        self.code = code

    def cancel(self):
        self.requestInterruption()

    def run(self):
        ok, msg = self.client.exchange_code_for_tokens(self.code)
        if not self.isInterruptionRequested():
            self.finished_exchange.emit(ok, msg)


class GoogleHealthCoordinator(QObject):
    """Deep coordinator owning Google Health config, single-flight sync/probe workers, and shutdown."""

    status_changed = Signal(bool)
    connect_probe_finished = Signal(bool)
    sync_started = Signal(str)
    sync_progress = Signal(int, int)
    sync_finished = Signal(int, int, str)
    sync_error = Signal(str)
    oauth_code_received = Signal(str)
    oauth_exchange_finished = Signal(bool, str)
    oauth_server_error = Signal(str)

    def __init__(
        self,
        parent: QObject | None = None,
        *,
        config: GoogleHealthConfig | None = None,
        bridge_transport: BridgeTransport | None = None,
    ):
        super().__init__(parent)
        self.config = config or GoogleHealthConfig()
        self.client = GoogleHealthClient(self.config, bridge_transport=bridge_transport)
        self.bridge_online = False
        self.sync_worker: GoogleHealthSyncWorker | None = None
        self.oauth_worker: OAuthCallbackWorker | None = None
        self._oauth_exchange_worker: _OAuthExchangeWorker | None = None
        self._status_probe_worker: _BridgeProbeWorker | None = None
        self._connect_probe_worker: _BridgeProbeWorker | None = None

    def status_snapshot(self, *, bridge_online: bool | None = None) -> GoogleHealthStatus:
        """Return a snapshot of connection state so UI views never reach into config fields."""
        online = self.bridge_online if bridge_online is None else bridge_online
        return GoogleHealthStatus(
            bridge_online=online,
            authenticated=self.config.is_authenticated(),
            user_email=self.config.user_email,
            last_synced=self.config.last_synced,
            auto_sync_enabled=self.config.auto_sync_enabled,
        )

    def probe_status(self, timeout: float = 0.3) -> bool:
        """Trigger a single-flight background bridge status probe."""
        if self._status_probe_worker is not None and self._status_probe_worker.isRunning():
            return False
        worker = _BridgeProbeWorker(self.client, timeout=timeout)

        def on_done(ok: bool):
            self.bridge_online = ok
            self.status_changed.emit(ok)

        worker.finished_probe.connect(on_done)
        self._status_probe_worker = worker
        worker.start()
        return True

    def probe_for_connect(self, timeout: float = 0.4) -> bool:
        """Trigger a single-flight probe for an explicit user connect action."""
        if self._connect_probe_worker is not None and self._connect_probe_worker.isRunning():
            return False
        worker = _BridgeProbeWorker(self.client, timeout=timeout)

        def on_done(ok: bool):
            self.bridge_online = ok
            self.status_changed.emit(ok)
            self.connect_probe_finished.emit(ok)

        worker.finished_probe.connect(on_done)
        self._connect_probe_worker = worker
        worker.start()
        return True

    def sync_readings(self, readings: list[Reading], *, auto: bool = False) -> bool:
        """Start a single-flight background sync batch."""
        if auto and not self.config.auto_sync_enabled:
            return False
        bp_readings = [r for r in readings if r.reading_type == "blood_pressure"]
        if not bp_readings:
            return False
        if self.sync_worker is not None and self.sync_worker.isRunning():
            return False

        worker = GoogleHealthSyncWorker(self.client, bp_readings)
        worker.sync_started.connect(self.sync_started.emit)
        worker.sync_progress.connect(self.sync_progress.emit)

        def on_finished(success: int, errors: int, summary: str):
            self.sync_finished.emit(success, errors, summary)
            self.probe_status()

        worker.sync_finished.connect(on_finished)
        if not auto:
            worker.sync_error.connect(self.sync_error.emit)
        self.sync_worker = worker
        worker.start()
        return True

    def start_oauth(self, port: int = 8088) -> str:
        """Start local OAuth callback server and return the Google authorization URL."""
        if self.oauth_worker is not None and self.oauth_worker.isRunning():
            self.oauth_worker.stop()
            self.oauth_worker.wait(500)
        worker = OAuthCallbackWorker(port=port)
        worker.code_received.connect(self.oauth_code_received.emit)
        worker.server_error.connect(self.oauth_server_error.emit)
        self.oauth_worker = worker
        worker.start()
        return self.client.get_authorization_url()

    def stop_oauth(self) -> None:
        if self.oauth_worker is not None:
            self.oauth_worker.stop()

    def exchange_oauth_code_async(self, code: str) -> bool:
        """Exchange OAuth authorization code off the Qt UI thread."""
        if self._oauth_exchange_worker is not None and self._oauth_exchange_worker.isRunning():
            return False
        worker = _OAuthExchangeWorker(self.client, code)

        def on_done(ok: bool, msg: str):
            if ok:
                self.status_changed.emit(self.bridge_online)
            self.oauth_exchange_finished.emit(ok, msg)

        worker.finished_exchange.connect(on_done)
        self._oauth_exchange_worker = worker
        worker.start()
        return True

    def disconnect_oauth(self) -> None:
        self.config.clear_tokens()
        self.status_changed.emit(self.bridge_online)

    def set_auto_sync(self, enabled: bool) -> None:
        self.config.auto_sync_enabled = enabled
        self.config.save()

    def shutdown(self) -> None:
        """Cooperatively stop and join every background worker owned by this coordinator."""
        if self.oauth_worker is not None:
            self.oauth_worker.stop()
        for worker, timeout_ms in (
            (self.sync_worker, 1500),
            (self._connect_probe_worker, 1500),
            (self._status_probe_worker, 1500),
            (self._oauth_exchange_worker, 1500),
            (self.oauth_worker, 1000),
        ):
            if worker is not None and worker.isRunning():
                if hasattr(worker, "cancel"):
                    worker.cancel()
                worker.wait(timeout_ms)
