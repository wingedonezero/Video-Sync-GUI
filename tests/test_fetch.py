"""The app's downloads (src/net/fetch.h, `vsg fetch`): libcurl on OpenSSL,
both built from libs/. Every fetch here is from a server the test itself
starts on this machine (web_server.py); nothing is fetched from outside.

And none could: tests/conftest.py sets VSG_FETCH_ONLY_LOCAL, with which
the fetch itself refuses any address that is not this machine's.

What is held to: the file arrives whole (its size and SHA-256 said); a
fetch that fails leaves no file and no half file, and what was there
before stays; an HTTP error is a failure; a server may send the request
on, but not from https to http and not for ever; an https server must
show a certificate the given list vouches for, for the name asked.
"""

import hashlib
import os
import subprocess
import time

import pytest

from helpers import VSG, vsg
from web_server import Site, closed_port, make_certificate

BODY = bytes(range(256)) * 40          # 10,240 bytes
LARGE = os.urandom(1024) * 3000        # 3,072,000 bytes


@pytest.fixture(scope="module")
def site():
    site = Site()
    site.routes.update({"/file.bin": ("body", BODY), "/large.bin": ("body", LARGE), "/empty": ("body", b""),
                        "/moved": ("redirect", "/moved-again"), "/moved-again": ("redirect", "/file.bin"),
                        "/round": ("redirect", "/round"), "/error": ("status", 500, b"the server's own words"),
                        "/forbidden": ("status", 403, b"no"), "/short": ("short", BODY), "/plain": ("no_length", BODY),
                        "/to-ftp": ("redirect", "ftp://127.0.0.1/file.bin")})
    yield site
    site.close()


def fetched(run) -> dict:
    assert run.status == "ok", [e for e in run.of("log") if e["level"] in ("error", "warning")]
    return run.one("fetched")


def failed(run, code: int = 870) -> str:
    assert run.status == "failed" and not run.of("fetched")
    assert len(run.log(code)) == 1, run.of("log")
    return run.log(code)[0]["text"]


def files_in(folder) -> list:
    return sorted(p.name for p in folder.iterdir() if p.name not in ("logs", "vsg.toml"))


def test_a_file_arrives_whole_with_its_size_and_checksum(config, tmp_path, site):
    to = tmp_path / "got.bin"
    run = vsg(config, "fetch", site.url("/file.bin"), str(to))
    assert fetched(run) == {"event": "fetched", "url": site.url("/file.bin"), "final_url": site.url("/file.bin"), "file": str(to),
                            "bytes": len(BODY), "sha256": hashlib.sha256(BODY).hexdigest()}
    assert to.read_bytes() == BODY and files_in(tmp_path) == ["got.bin"]
    progress = [e["done"] for e in run.of("progress")]
    assert progress[0] == 0 and progress[-1] == 1 and progress == sorted(progress)
    said = [e["text"] for e in run.of("log") if e["level"] == "info"]
    assert said[0].startswith(f"Downloading {site.url('/file.bin')} (libcurl/8.23.0 OpenSSL/3.5.10")
    assert said[1] == f"Downloaded {to}: {len(BODY)} bytes"


def test_the_request_says_only_what_the_app_is(config, tmp_path, site):
    site.requests.clear()
    fetched(vsg(config, "fetch", site.url("/file.bin"), str(tmp_path / "got.bin")))
    path, headers = site.requests[-1]
    assert path == "/file.bin" and headers["User-Agent"] == "Video-Sync-GUI"
    assert set(headers) == {"Host", "User-Agent", "Accept"}


def test_a_large_file_and_one_whose_size_is_not_said(config, tmp_path, site):
    large = fetched(vsg(config, "fetch", site.url("/large.bin"), str(tmp_path / "large.bin")))
    assert large["bytes"] == len(LARGE) and large["sha256"] == hashlib.sha256(LARGE).hexdigest()
    plain = fetched(vsg(config, "fetch", site.url("/plain"), str(tmp_path / "plain.bin")))
    assert plain["bytes"] == len(BODY) and (tmp_path / "plain.bin").read_bytes() == BODY
    empty = fetched(vsg(config, "fetch", site.url("/empty"), str(tmp_path / "empty.bin")))
    assert empty["bytes"] == 0 and (tmp_path / "empty.bin").read_bytes() == b""


def test_a_request_sent_on_is_followed_and_said(config, tmp_path, site):
    got = fetched(vsg(config, "fetch", site.url("/moved"), str(tmp_path / "got.bin")))
    assert got["url"] == site.url("/moved") and got["final_url"] == site.url("/file.bin") and got["bytes"] == len(BODY)


@pytest.mark.parametrize("path, why", [("/nothing-here", "404"), ("/error", "500"), ("/forbidden", "403"), ("/round", "redirect"),
                                       ("/short", ""), ("/to-ftp", "")])
def test_a_fetch_that_fails_leaves_what_was_there(config, tmp_path, site, path, why):
    to = tmp_path / "kept.bin"
    to.write_bytes(b"what was there before")
    text = failed(vsg(config, "fetch", site.url(path), str(to)))
    assert site.url(path) in text and why in text
    assert to.read_bytes() == b"what was there before"
    assert files_in(tmp_path) == ["kept.bin"]  # no half file beside it


def test_a_server_that_is_not_there(config, tmp_path):
    text = failed(vsg(config, "fetch", f"http://127.0.0.1:{closed_port()}/file.bin", str(tmp_path / "got.bin")))
    assert "connect" in text.lower() and not (tmp_path / "got.bin").exists()


@pytest.mark.parametrize("address", ["https://example.com/file.bin", "http://127.0.0.1.example.com/file.bin", "http://someone@127.0.0.1/file.bin",
                                     "https://www.edrdg.org/pub/Nihongo/JMdict_e.gz", "http://localhost.example/x", "http://[2001:db8::1]/x"])
def test_a_test_run_fetches_from_this_machine_only(config, tmp_path, address):
    # (tests/conftest.py sets VSG_FETCH_ONLY_LOCAL for every program a test starts: nothing is sent to these)
    assert os.environ["VSG_FETCH_ONLY_LOCAL"] == "1"
    text = failed(vsg(config, "fetch", address, str(tmp_path / "got.bin")), 871)
    assert "may fetch only from this machine" in text and not (tmp_path / "got.bin").exists()


def test_a_test_run_is_not_sent_on_away_from_this_machine(config, tmp_path, site):
    # (192.0.2.1 is an address kept for documentation: nothing answers there; the connection is never tried)
    site.routes["/away"] = ("redirect", "http://192.0.2.1:9/file.bin")
    began = time.monotonic()
    text = failed(vsg(config, "fetch", site.url("/away"), str(tmp_path / "got.bin")), 871)
    assert "sent on to an address that is not this machine's" in text and time.monotonic() - began < 10
    assert not (tmp_path / "got.bin").exists()


@pytest.mark.parametrize("address", ["ftp://127.0.0.1/file.bin", "file:///etc/hostname", "127.0.0.1/file.bin", "HTTPS//x"])
def test_an_address_that_is_neither_http_nor_https_is_refused(config, tmp_path, address):
    assert "no http or https address" in failed(vsg(config, "fetch", address, str(tmp_path / "got.bin")), 871)
    assert not (tmp_path / "got.bin").exists()


def test_a_folder_that_is_not_there(config, tmp_path, site):
    text = failed(vsg(config, "fetch", site.url("/file.bin"), str(tmp_path / "no" / "such" / "got.bin")))
    assert "cannot be written" in text


# ---- https ----
@pytest.fixture(scope="module")
def secure(tmp_path_factory):
    folder = tmp_path_factory.mktemp("certificates")
    own = make_certificate(folder, "own", "DNS:localhost,IP:127.0.0.1")
    other = make_certificate(folder, "other", "DNS:elsewhere.example")
    if own is None or other is None:
        pytest.skip("the machine has no openssl program to make a test certificate with")
    plain = Site()
    plain.routes["/file.bin"] = ("body", BODY)
    site, wrong_name = Site(tls=own), Site(tls=other)
    site.routes.update({"/file.bin": ("body", BODY), "/moved": ("redirect", "/file.bin"), "/to-http": ("redirect", plain.url("/file.bin"))})
    wrong_name.routes["/file.bin"] = ("body", BODY)
    yield {"site": site, "wrong_name": wrong_name, "cert": str(own[0]), "other_cert": str(other[0])}
    for one in (plain, site, wrong_name):
        one.close()


def test_https_with_a_certificate_the_list_vouches_for(config, tmp_path, secure):
    site = secure["site"]
    for host in ("127.0.0.1", "localhost"):
        got = fetched(vsg(config, "fetch", site.url("/file.bin", host), str(tmp_path / "got.bin"), env={"SSL_CERT_FILE": secure["cert"]}))
        assert got["bytes"] == len(BODY) and got["sha256"] == hashlib.sha256(BODY).hexdigest()
    moved = fetched(vsg(config, "fetch", site.url("/moved"), str(tmp_path / "got.bin"), env={"SSL_CERT_FILE": secure["cert"]}))
    assert moved["final_url"] == site.url("/file.bin")


def test_https_with_a_certificate_nobody_vouches_for_is_refused(config, tmp_path, secure):
    site = secure["site"]
    env = {k: v for k, v in os.environ.items() if k != "SSL_CERT_FILE"}
    # the machine's own list does not know the test's certificate
    out = subprocess.run([str(VSG), "--json", "--config", str(config), "fetch", site.url("/file.bin"), str(tmp_path / "got.bin")],
                         capture_output=True, text=True, timeout=120, env=env)
    assert '"status":"failed"' in out.stdout.replace(" ", "") and "certificate" in out.stdout.lower()
    assert not (tmp_path / "got.bin").exists()
    # nor does a list that holds another certificate
    text = failed(vsg(config, "fetch", site.url("/file.bin"), str(tmp_path / "got.bin"), env={"SSL_CERT_FILE": secure["other_cert"]}))
    assert "certificate" in text.lower() and not (tmp_path / "got.bin").exists()


def test_https_for_another_name_than_the_certificates_is_refused(config, tmp_path, secure):
    text = failed(vsg(config, "fetch", secure["wrong_name"].url("/file.bin"), str(tmp_path / "got.bin"), env={"SSL_CERT_FILE": secure["other_cert"]}))
    assert "certificate" in text.lower() and not (tmp_path / "got.bin").exists()


def test_https_without_a_certificate_list_is_refused(config, tmp_path, secure):
    text = failed(vsg(config, "fetch", secure["site"].url("/file.bin"), str(tmp_path / "got.bin"), env={"SSL_CERT_FILE": str(tmp_path / "no-such-list.pem")}))
    assert "ca cert" in text.lower() and not (tmp_path / "got.bin").exists()


def test_https_is_never_sent_on_to_http(config, tmp_path, secure):
    text = failed(vsg(config, "fetch", secure["site"].url("/to-http"), str(tmp_path / "got.bin"), env={"SSL_CERT_FILE": secure["cert"]}))
    assert secure["site"].url("/to-http") in text and not (tmp_path / "got.bin").exists()


def test_the_command_in_words(config, tmp_path, site):
    out = subprocess.run([str(VSG), "--config", str(config), "fetch", site.url("/moved"), str(tmp_path / "got.bin")], capture_output=True, text=True, timeout=120)
    assert out.returncode == 0, out.stderr
    assert f"{tmp_path / 'got.bin'}: {len(BODY)} bytes, sha256 {hashlib.sha256(BODY).hexdigest()} (from {site.url('/file.bin')})" in out.stdout.split("\n")


@pytest.mark.parametrize("program", ["vsg", "vsg-gui"])
def test_the_programs_keep_libcurl_and_openssl_to_themselves(program):
    # The window loads Qt, which may load the machine's own OpenSSL or libcurl; were our copies' names open to
    # other code in the program, that code would land in ours (mk/modules.mk: the net bundle).
    from helpers import DIST
    names = subprocess.run(["nm", "-D", "--defined-only", str(DIST / program)], capture_output=True, text=True, timeout=120).stdout.split("\n")
    opened = [n.split()[-1] for n in names if n.strip()]
    assert len(opened) > 1000  # (our own names are open, for the crash handler's call stack)
    theirs = [n for n in opened if n.startswith(("curl_", "Curl_", "SSL_", "EVP_", "X509_", "OPENSSL_", "CRYPTO_", "BIO_", "ERR_", "RSA_", "TLS_"))]
    assert not theirs, theirs[:10]
