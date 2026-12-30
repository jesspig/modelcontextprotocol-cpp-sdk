#!/bin/bash

set -e

if [[ "${1:-}" == "--help" || "${1:-}" == "-h" ]]; then
    cat <<'EOF'
Usage: scripts/run-conformance.sh [server|client| --help] [extra conformance args...]

Runs @modelcontextprotocol/conformance@0.2.0 against the local C++ fixture.
  MODE=server|client (default: server)
  CONFORMANCE_SPEC_VERSION=2025-11-25 (legacy) | 2026-07-28 (modern, --requirements)
  PORT=3010, BUILD_PRESET=debug
  Extra args are forwarded to the referee (e.g. --suite extensions, --suite auth, --force).
EOF
    exit 0
fi

MODE="${1:-server}"
BASELINE_CHECK_ARGS=()
if [[ "${MODE}" == "baseline-check" && $# -ge 3 ]]; then
    for arg in "$2" "$3"; do
        case "$arg" in
        /*) BASELINE_CHECK_ARGS+=("$arg") ;;
        *) BASELINE_CHECK_ARGS+=("$(pwd)/${arg}") ;;
        esac
    done
fi
shift || true

PORT="${PORT:-3010}"
BUILD_PRESET="${BUILD_PRESET:-debug}"
CONFORMANCE_SPEC_VERSION="${CONFORMANCE_SPEC_VERSION:-2025-11-25}"
BASELINE="tests/conformance/baseline.yaml"
case "${CONFORMANCE_SPEC_VERSION}" in
2026-07-28) BASELINE="tests/conformance/baseline-2026-07-28.yaml" ;;
2025-11-25) BASELINE="tests/conformance/baseline-2025-11-25.yaml" ;;
*) BASELINE="tests/conformance/baseline.yaml" ;;
esac
CONFORMANCE_PKG="@modelcontextprotocol/conformance@0.2.0"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="${MCP_CONFORMANCE_REPO_ROOT:-$(git rev-parse --show-toplevel 2>/dev/null || (cd "${SCRIPT_DIR}/.." && pwd))}"
cd "${REPO_ROOT}"

BIN_DIR="build/${BUILD_PRESET}/examples/conformance"
resolve_binary() {
    local name="$1"
    local subdir="${name#conformance-}"
    local target_dir="${BIN_DIR}/${subdir}"
    if [ -f "${target_dir}/${name}.exe" ]; then
        echo "${target_dir}/${name}.exe"
        return 0
    fi
    if [ -f "${target_dir}/${name}" ]; then
        echo "${target_dir}/${name}"
        return 0
    fi
    if [ -f "${BIN_DIR}/${name}.exe" ]; then
        echo "Warning: ${target_dir} not found; falling back to legacy layout ${BIN_DIR}" >&2
        echo "${BIN_DIR}/${name}.exe"
        return 0
    fi
    if [ -f "${BIN_DIR}/${name}" ]; then
        echo "Warning: ${target_dir} not found; falling back to legacy layout ${BIN_DIR}" >&2
        echo "${BIN_DIR}/${name}"
        return 0
    fi
    echo "${target_dir}/${name}"
}

run_referee() {
    npx -y "${CONFORMANCE_PKG}" "$@"
}

parse_baseline_entries() {
    local current="server" line trimmed inline id
    while IFS= read -r line || [[ -n "$line" ]]; do
        trimmed="${line#"${line%%[![:space:]]*}"}"
        trimmed="${trimmed%%#*}"
        trimmed="${trimmed%"${trimmed##*[![:space:]]}"}"
        case "$trimmed" in
            server:*) current="server" ;;
            client:*) current="client" ;;
        esac
        case "$trimmed" in
            server:*\[*\]*|client:*\[*\]*)
                inline="${trimmed#*\[}"
                inline="${inline%\]*}"
                for id in ${inline//,/ }; do
                    if [[ -n "$id" ]]; then echo "${current}:${id}"; fi
                done
                ;;
            -*)
                id="${trimmed#- }"
                id="${id#"${id%%[![:space:]]*}"}"
                if [[ -n "$id" ]]; then echo "${current}:${id}"; fi
                ;;
        esac
    done < "$1"
}

check_baseline_growth() {
    local old_file="$1" new_file="$2"
    if [[ ! -r "${old_file}" ]]; then
        echo "Error: baseline file is not readable: ${old_file}" >&2
        return 1
    fi
    if [[ ! -r "${new_file}" ]]; then
        echo "Error: baseline file is not readable: ${new_file}" >&2
        return 1
    fi
    local -A old_entries=()
    local key
    while IFS= read -r key; do
        old_entries["$key"]=1
    done < <(parse_baseline_entries "$old_file")
    while IFS= read -r key; do
        if [[ -z "${old_entries[$key]+x}" ]]; then
            echo "BLOCKED: baseline grew with $key" >&2
            return 1
        fi
    done < <(parse_baseline_entries "$new_file")
    echo "OK: no new baseline entries"
}

case "${MODE}" in
server)
    SERVER_BIN="$(resolve_binary conformance-server)"
    if [ ! -f "${SERVER_BIN}" ]; then
        echo "Error: ${SERVER_BIN} not found. Build first (see AGENTS.md)."
        exit 1
    fi
    SERVER_URL="http://localhost:${PORT}/mcp"

    if (: > "/dev/tcp/localhost/${PORT}") 2>/dev/null; then
        echo "Error: port ${PORT} is already in use."
        echo "Stop the stale process first or set PORT to a free port."
        exit 1
    fi

    if [ "${CONFORMANCE_SPEC_VERSION}" = "2026-07-28" ]; then
        SERVER_ARGS="--stateless"
        SPEC_ARGS="--requirements 2026-07-28"
        PROBE_BODY='{"jsonrpc":"2.0","id":0,"method":"server/discover","params":{}}'
    else
        SERVER_ARGS=""
        SPEC_ARGS="--spec-version ${CONFORMANCE_SPEC_VERSION}"
        PROBE_BODY='{"jsonrpc":"2.0","id":0,"method":"initialize","params":{"protocolVersion":"'${CONFORMANCE_SPEC_VERSION}'","capabilities":{},"clientInfo":{"name":"probe","version":"1.0"}}}'
    fi

    echo "Starting conformance test server on port ${PORT}..."
    "${SERVER_BIN}" --port "${PORT}" ${SERVER_ARGS} &
    SERVER_PID=$!

    cleanup() {
        echo "Stopping server (PID: ${SERVER_PID})..."
        kill "${SERVER_PID}" 2>/dev/null || true
        wait "${SERVER_PID}" 2>/dev/null || true
    }
    trap cleanup EXIT

    echo "Waiting for server to be ready..."
    MAX_RETRIES=30
    RETRY_COUNT=0
    probe_ready() {
        curl -s --max-time 2 -X POST "${SERVER_URL}" \
            -H "Content-Type: application/json" \
            -H "Accept: application/json, text/event-stream" \
            -d "${PROBE_BODY}" \
            > /dev/null 2>&1
    }
    while ! probe_ready; do
        if ! kill -0 "${SERVER_PID}" 2>/dev/null; then
            echo "Server process exited unexpectedly"
            exit 1
        fi
        RETRY_COUNT=$((RETRY_COUNT + 1))
        if [ "${RETRY_COUNT}" -ge "${MAX_RETRIES}" ]; then
            echo "Server failed to start after ${MAX_RETRIES} attempts"
            exit 1
        fi
        sleep 0.5
    done

    echo "Server is ready. Running conformance tests..."
    # shellcheck disable=SC2086
    run_referee server --url "${SERVER_URL}" \
        ${SPEC_ARGS} \
        --expected-failures "${BASELINE}" \
        "$@"
    ;;
client)
    CLIENT_BIN="$(resolve_binary conformance-client)"
    if [ ! -f "${CLIENT_BIN}" ]; then
        echo "Error: ${CLIENT_BIN} not found. Build first (see AGENTS.md)."
        exit 1
    fi
    case "${CLIENT_BIN}" in
    /*|?:*) ;;
    *) CLIENT_BIN="${REPO_ROOT}/${CLIENT_BIN}" ;;
    esac
    if [ "${CONFORMANCE_SPEC_VERSION}" = "2026-07-28" ]; then
        # shellcheck disable=SC2086
        run_referee client --command "${CLIENT_BIN}" \
            --requirements 2026-07-28 \
            --expected-failures "${BASELINE}" \
            "$@"
    else
        run_referee client --command "${CLIENT_BIN}" \
            --suite core \
            --spec-version "${CONFORMANCE_SPEC_VERSION}" \
            --expected-failures "${BASELINE}" \
            "$@"
    fi
    ;;
baseline-check)
    if [[ ${#BASELINE_CHECK_ARGS[@]} -lt 2 ]]; then
        echo "Usage: $0 baseline-check <old.yaml> <new.yaml>" >&2
        exit 2
    fi
    check_baseline_growth "${BASELINE_CHECK_ARGS[0]}" "${BASELINE_CHECK_ARGS[1]}"
    ;;
*)
    echo "Usage: $0 [server|client|baseline-check] [extra conformance args...]"
    exit 1
    ;;
esac

echo "Conformance tests completed."
