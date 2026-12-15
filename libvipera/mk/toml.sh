# shellcheck shell=bash
# toml_get FILE SECTION KEY  -> prints the value of a simple TOML key
# Handles: key = "str", key = 123, key = true, key = ["a","b"] (-> a,b)
toml_get() {
  awk -v want_sec="$2" -v want_key="$3" '
    /^[[:space:]]*#/ { next }
    /^[[:space:]]*\[/ { s=$0; gsub(/^[[:space:]]*\[|\][[:space:]]*$/, "", s); sec=s; next }
    {
      line=$0; sub(/[[:space:]]+#.*$/, "", line)
      eq=index(line, "="); if (!eq) next
      k=substr(line, 1, eq-1); v=substr(line, eq+1)
      gsub(/^[[:space:]]+|[[:space:]]+$/, "", k); gsub(/^[[:space:]]+|[[:space:]]+$/, "", v)
      if (sec==want_sec && k==want_key) {
        if (v ~ /^\[/) { gsub(/[\[\]" ]/, "", v) } else { gsub(/^"|"$/, "", v) }
        print v; exit
      }
    }' "$1"
}
