#!/usr/bin/env python3
"""Count USDC donations to the PCPS4 address on Base and write docs/donate/raised.json.

Run hourly by .github/workflows/donations.yml. Reads only public blockchain data
(USDC Transfer events to the donation address) through a free public Base RPC,
scanning new blocks since the last run. No keys or accounts are involved.
"""
import json, os, sys, time, urllib.request

RPCS = ["https://base-rpc.publicnode.com", "https://mainnet.base.org"]
USDC = "0x833589fCD6eDb6E08f4c7C32D4f71b54bdA02913"
ADDRESS = "0x4918ddd712990b7a52c20c35af2227f5d1d6757f"
TRANSFER = "0xddf252ad1be2c89b69c2b068fc378daa952ba7f163c4a11628f55a4df523b3ef"
START_BLOCK = 68352122          # 10 Dec 2026 00:00 UTC, before the page went live
CHUNK = 49_999                  # publicnode allows at most 50,000 blocks per query
# Senders that aren't donors: the developer's own test wallet.
EXCLUDE = {"0x857ac52dbcfaa38695c0f448f2494ae04c4db9bb"}
OUT = os.path.join(os.path.dirname(__file__), "..", "..", "docs", "donate", "raised.json")


def rpc(method, params):
    last = None
    for url in RPCS:
        for attempt in range(3):
            try:
                req = urllib.request.Request(url, data=json.dumps(
                    {"jsonrpc": "2.0", "id": 1, "method": method, "params": params}).encode(),
                    headers={"content-type": "application/json", "User-Agent": "pcps4-donations"})
                r = json.load(urllib.request.urlopen(req, timeout=30))
                if "error" in r:
                    raise RuntimeError(r["error"])
                return r["result"]
            except Exception as e:  # try again, then the next RPC
                last = e
                time.sleep(2 * (attempt + 1))
    raise SystemExit(f"RPC failed: {last}")


def main():
    try:
        data = json.load(open(OUT))
    except (OSError, ValueError):
        data = {}
    seen = {t["tx"] + ":" + str(t["log"]) for t in data.get("transfers", [])}
    transfers = data.get("transfers", [])
    frm = int(data.get("last_block", START_BLOCK - 1)) + 1
    head = int(rpc("eth_blockNumber", []), 16) - 5   # stay a few blocks behind the tip
    topic_to = "0x" + "0" * 24 + ADDRESS[2:].lower()
    while frm <= head:
        to = min(frm + CHUNK, head)
        logs = rpc("eth_getLogs", [{"fromBlock": hex(frm), "toBlock": hex(to), "address": USDC,
                                    "topics": [TRANSFER, None, topic_to]}])
        for lg in logs:
            sender = "0x" + lg["topics"][1][-40:].lower()
            key = lg["transactionHash"] + ":" + str(int(lg["logIndex"], 16))
            if sender in EXCLUDE or key in seen:
                continue
            seen.add(key)
            transfers.append({"tx": lg["transactionHash"], "log": int(lg["logIndex"], 16),
                              "block": int(lg["blockNumber"], 16),
                              "usdc": int(lg["data"], 16) / 1e6})
        frm = to + 1
    usdc = round(sum(t["usdc"] for t in transfers), 2)
    paypal = float(data.get("paypal_usd", 0))       # filled in by hand until PayPal is automated
    out = {"usdc": usdc, "paypal_usd": paypal, "total_usd": round(usdc + paypal, 2),
           "donations": len(transfers), "last_block": head,
           "updated": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()), "transfers": transfers}
    if {k: v for k, v in out.items() if k != "updated"} == {k: v for k, v in data.items() if k != "updated"}:
        print("no change"); return
    json.dump(out, open(OUT, "w"), indent=1)
    print(f"USDC {usdc} from {len(transfers)} donation(s); total US${out['total_usd']}")


if __name__ == "__main__":
    main()
