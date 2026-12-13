#!/usr/bin/env bash
# beer.hive cluster benchmark: N nodes (one process each) on loopback.
#
#   bash tests/integration/benchmarks/hive_cluster.sh [N...]    default: 4 16 32
#
# Each node listens on BASE+i, connects to every lower-numbered node (the
# inbound side registers the reverse direction, so that is a full mesh),
# then measures:
#   mesh   ms from its first connect until it sees all N-1 peers
#   rtt    mean ask round trip to one peer (sequential asks)
#   round  ms to ask every peer once, one after the other
#   conc   asks/s with one task per peer asking at the same time
# The driver adds idle CPU (heartbeats only) and RSS per node.
set -u
export LC_ALL=C

BEER="${BEER:-$(cd "$(dirname "$0")/../../.." && pwd)/bin/beerlang}"
LIB="${HIVE_LIB:-$(cd "$(dirname "$0")/../../.." && pwd)/lib}"
BASE="${HIVE_BENCH_PORT:-17700}"
SEQ_ASKS="${SEQ_ASKS:-200}"
CONC_ASKS="${CONC_ASKS:-20}"
IDLE_S="${IDLE_S:-15}"
SIZES=("$@"); [ ${#SIZES[@]} -eq 0 ] && SIZES=(4 16 32)

cpu_seconds() {  # total CPU time of the pids, in seconds (ps TIME is [dd-]hh:mm:ss or mm:ss.cc)
    ps -o time= -p "$(echo "$@" | tr ' ' ',')" 2>/dev/null | awk '
        { n = split($1, p, /[-:]/); s = 0
          for (i = 1; i <= n; i++) s = s * 60 + p[i]
          if (n == 4) s = p[1] * 86400 + p[2] * 3600 + p[3] * 60 + p[4]
          t += s }
        END { printf "%.2f", t }'
}

run_cluster() {
    local n=$1 dir pids=()
    dir=$(mktemp -d "${TMPDIR:-/tmp}/hive_bench.XXXXXX")
    for ((i = 0; i < n; i++)); do
        cat > "$dir/node$i.beer" <<EOF
(require '[beer.hive :as hive])
(def me $i)
(def n $n)
(def dir "$dir")
(defn file? [p] (try (slurp p) true (catch e false)))
(defn wait-for [p] (loop [] (when (not (file? p)) (sleep 20) (recur))))
(defn ms [t0] (/ (- (nano-time) t0) 1000000.0))
(defn peer [j] {:node (str "n" j) :actor "echo"})
(defn phase! [s] (spit (str dir "/phase" me) s))

(hive/start-node! {:host "127.0.0.1" :port (+ $BASE me) :secret "bench"} (str "n" me))
(hive/spawn-actor (fn [st msg] {:reply msg :state st}) nil {:name :echo})
(spit (str dir "/ready" me) "")
(wait-for (str dir "/go"))

(def t0 (nano-time))
(doseq [j (range me)] (hive/connect-node! (str "n" j) "127.0.0.1" (+ $BASE j)))
(loop [] (when (< (count (beer.hive.node/members)) (dec n)) (sleep 5) (recur)))
(def mesh-ms (ms t0))
(spit (str dir "/meshed" me) "")
(loop [] (when (< (count (filter (fn [i] (file? (str dir "/meshed" i))) (range n))) n)
           (sleep 20) (recur)))

(def other (peer (mod (inc me) n)))
(def t1 (nano-time))
(def done (atom 0))
(phase! "seq")
(dotimes [_ $SEQ_ASKS] (hive/ask other :ping) (swap! done inc) (phase! (str "seq " @done " to " (:node other))))
(def rtt-us (/ (* 1000.0 (ms t1)) $SEQ_ASKS))

(def peers (map peer (filter (fn [j] (not= j me)) (range n))))
(def t2 (nano-time))
(doseq [p peers] (phase! (str "round asking " (:node p))) (hive/ask p :ping))
(def round-ms (ms t2))

(phase! "conc")
(def t3 (nano-time))
(def tasks (map (fn [p] (spawn (fn [] (dotimes [_ $CONC_ASKS] (hive/ask p :ping))))) peers))
(doseq [t tasks] (await t))
(def conc-per-s (/ (* (count peers) $CONC_ASKS) (/ (ms t3) 1000.0)))

(spit (str dir "/result" me) (pr-str [mesh-ms rtt-us round-ms conc-per-s]))
(phase! "done")
(wait-for (str dir "/stop"))
(hive/stop-node!)
(phase! "stopped")
EOF
        BEERPATH="$LIB" "$BEER" "$dir/node$i.beer" >"$dir/out$i" 2>&1 </dev/null &
        pids+=($!)
    done

    wait_files() {  # prefix count timeout-s
        local deadline=$((SECONDS + $3))
        while [ "$(ls "$dir" | grep -c "^$1[0-9]*$")" -lt "$2" ]; do
            [ $SECONDS -ge $deadline ] && return 1
            sleep 0.1
        done
    }
    local status=ok
    wait_files ready "$n" 30 || status="timeout waiting for nodes to listen"
    [ "$status" = ok ] && { touch "$dir/go"; wait_files result "$n" "${RESULT_TIMEOUT:-300}" || status="timeout waiting for results"; }

    if [ "$status" = ok ]; then
        local cpu0 cpu1 rss
        cpu0=$(cpu_seconds "${pids[@]}")
        sleep "$IDLE_S"
        cpu1=$(cpu_seconds "${pids[@]}")
        rss=$(ps -o rss= -p "$(echo "${pids[@]}" | tr ' ' ',')" | awk '{t += $1} END {printf "%.1f", t / NR / 1024}')
        for f in "$dir"/result*; do cat "$f"; echo; done | tr -d '[]' | awk -v n="$n" -v idle="$IDLE_S" -v c0="$cpu0" -v c1="$cpu1" -v rss="$rss" '
            { m += $1; if ($1 > mm) mm = $1; r += $2; rd += $3; if ($3 > rdm) rdm = $3; c += $4 }
            END {
              printf "%4d nodes | mesh avg %7.1f ms max %7.1f | rtt %6.0f us | round avg %7.1f ms max %7.1f | conc %7.0f asks/s total | idle CPU %5.2f%% per node | RSS %5.1f MB/node\n",
                n, m / n, mm, r / n, rd / n, rdm, c, (c1 - c0) / idle / n * 100, rss }'
    else
        echo "$(printf '%4d' "$n") nodes | FAILED: $status"
        for f in "$dir"/out*; do [ -s "$f" ] && { echo "--- $f"; tail -5 "$f"; }; done
        for ((i = 0; i < n; i++)); do [ -f "$dir/result$i" ] || echo "     node $i stuck at: $(cat "$dir/phase$i" 2>/dev/null || echo "before seq")"; done
    fi
    # Nodes exit by themselves after stop-node!; report how long that takes
    touch "$dir/stop"
    local t_stop=$SECONDS alive
    while :; do
        alive=0
        for p in "${pids[@]}"; do kill -0 "$p" 2>/dev/null && alive=$((alive + 1)); done
        [ $alive -eq 0 ] && { echo "     all nodes exited $((SECONDS - t_stop))s after stop"; break; }
        [ $((SECONDS - t_stop)) -ge 15 ] && { echo "     $alive nodes still running 15s after stop: killed"; kill "${pids[@]}" 2>/dev/null; break; }
        sleep 0.2
    done
    wait 2>/dev/null
    [ -n "${KEEP:-}" ] && echo "     kept $dir" || rm -rf "$dir"
}

echo "beer.hive cluster benchmark: $("$BEER" --version)"
echo "seq asks $SEQ_ASKS, concurrent asks $CONC_ASKS per peer, idle window ${IDLE_S}s"
for n in "${SIZES[@]}"; do run_cluster "$n"; done
