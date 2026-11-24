# check_log.awk - checks one run's output of library_reservation.
#   awk -v capacity=5 -v total=15 -f tests/check_log.awk output.txt
# Prints "OK" or the problems found, and exits with status 0 only if all is well.
/Submitted reservation #/ {
    match($0, /#[0-9]+/); id = substr($0, RSTART + 1, RLENGTH - 1) + 0
    submitted[id]++
    if (id != last_submitted + 1) problem("submitted out of order: #" id)
    last_submitted = id
}
/Took reservation #/ {
    match($0, /#[0-9]+/); id = substr($0, RSTART + 1, RLENGTH - 1) + 0
    taken[id]++
    if (id != last_taken + 1) problem("taken out of FIFO order: #" id)
    last_taken = id
}
/ (APPROVED|REJECTED): book / {
    match($0, /book [0-9]+/); book = substr($0, RSTART + 5, RLENGTH - 5) + 0
    if ($0 ~ /APPROVED/ && book % 2 != 0) problem("odd book approved: " $0)
    if ($0 ~ /REJECTED/ && book % 2 == 0) problem("even book rejected: " $0)
    processed++
}
/ [0-9]+\/[0-9]+/ {
    # every "N/capacity" queue size printed must be between 0 and the capacity
    line = $0
    while (match(line, / [0-9]+\/[0-9]+/)) {
        split(substr(line, RSTART + 1, RLENGTH - 1), part, "/")
        if (part[1] + 0 > capacity || part[1] + 0 < 0) problem("queue size " part[1] " out of range")
        if (part[1] + 0 > peak) peak = part[1] + 0
        line = substr(line, RSTART + RLENGTH)
    }
}
/Consistency checks *: all passed/ { consistent = 1 }
function problem(text) { problems++; print "  problem: " text }
END {
    for (id = 1; id <= total; id++) {
        if (submitted[id] != 1) problem("reservation #" id " submitted " submitted[id] + 0 " times")
        if (taken[id] != 1) problem("reservation #" id " taken " taken[id] + 0 " times")
    }
    if (processed != total) problem("processed " processed + 0 " reservations")
    if (!consistent) problem("program's own consistency checks did not pass")
    if (problems == 0) printf "OK (peak queue %d/%d)\n", peak, capacity
    exit problems ? 1 : 0
}
