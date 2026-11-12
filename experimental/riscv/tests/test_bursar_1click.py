"""1click check accepts both implicit Intents account forms.

The ed25519 account is 64 hex digits. The P-256 account is 0x and 40 hex
digits. A spilled P-256 account arrives as @file; the text in the file is
the account. Same vectors as bursar-near test/fixtures/implicit-accounts.json.
"""

import json
import shutil
import subprocess
from pathlib import Path

import pytest

ETH = Path(__file__).parent.parent / "chipformer" / "rv" / "env" / "eth"
ENV = ETH.parent
STUB = Path(__file__).parent / "eth_host_stub"
MAIN = Path(__file__).parent / "bursar_host_main.c"
VECTORS = json.loads((Path(__file__).parent / "data" / "implicit-accounts.json").read_text())
ASSET = "nep141:17208628f84f5d6ad33f0da3bbbeb27ffcb398eac501a31bd6ad2011e36133a1"
NOW = "1794000000"


def quote(account: str) -> str:
    body = {
        "signature": "ed25519:x",
        "quoteRequest": {
            "dry": False,
            "recipient": account,
            "refundTo": account,
            "destinationAsset": ASSET,
        },
        "quote": {
            "depositAddress": "ab" * 32,
            "amountIn": "20000",
            "minAmountOut": "0",
            "deadline": "2026-12-01T00:00:00Z",
        },
    }
    return json.dumps(body, separators=(",", ":")).encode().hex()


@pytest.fixture(scope="module")
def bursar(tmp_path_factory):
    cc = shutil.which("cc")
    if cc is None:
        pytest.skip("host cc required")
    d = tmp_path_factory.mktemp("bursar_1click")
    exe = d / "bursar"
    srcs = [MAIN, ETH / "bursar_entry.c", ETH / "nops.c", ETH / "u128.c", ETH / "borsh.c", ETH / "b58.c"]
    r = subprocess.run(
        [cc, "-std=c11", "-g", "-O1", "-DBURSAR_NEAR", "-DBURSAR_NO_MAIN", "-DHOST_FUZZ",
         "-I", str(STUB), "-I", str(ENV), "-I", str(ETH),
         *[str(s) for s in srcs], "-o", str(exe)],
        capture_output=True, text=True)
    assert r.returncode == 0, r.stderr[-4000:]
    return exe


def run(exe, cmd: str, files: list[tuple[str, str]]) -> str:
    args = [str(exe), cmd]
    for name, text in files:
        args.extend([name, text])
    r = subprocess.run(args, capture_output=True, text=True)
    assert r.returncode == 0, r.stderr[-2000:]
    return r.stdout


@pytest.mark.parametrize("vector", VECTORS, ids=[row["name"] for row in VECTORS])
def test_literal_account(bursar, vector):
    account = vector["account"]
    cmd = f"1click check @quote {account} {account} {ASSET} 0 20000 {NOW} -"
    assert run(bursar, cmd, [("quote", quote(account))]) == "ok\n"


@pytest.mark.parametrize("vector", VECTORS, ids=[row["name"] for row in VECTORS])
def test_spilled_account(bursar, vector):
    account = vector["account"]
    cmd = f"1click check @quote @acct @acct {ASSET} 0 20000 {NOW} -"
    assert run(bursar, cmd, [("quote", quote(account)), ("acct", account)]) == "ok\n"
