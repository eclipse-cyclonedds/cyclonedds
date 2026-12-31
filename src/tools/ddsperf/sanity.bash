exitcode=0
# RSS/samples/roundtrip numbers are based on experimentation on Travis
d=bin
[ -n "${BUILD_TYPE}" -a -d bin/${BUILD_TYPE} ] && d=bin/${BUILD_TYPE}
dur=30
declare -a pids

# Only check RSS if address sanitizer not used, the check here is a bit
# sloppy, but probably good enough
qrss="-Qrss:10"
if expr "${SANITIZER}" : '.*address' ; then
    echo "address sanitizer enabled in build, not checking RSS"
    qrss=""
fi

# Checking the entire WHC on every operation makes the publisher so slow in debug
# builds that pings are starved, so leave that check out of this throughput test.
# Settings in CYCLONEDDS_URI accumulate, so it has to be removed, not overridden.
export CYCLONEDDS_URI="${CYCLONEDDS_URI//rhc,whc/rhc}"

# The publisher keeps freed samples and WHC nodes in bounded free lists, so a short
# stall of the subscriber permanently raises its live memory by up to about 1.5MB.
# Allow for that, a real leak still exceeds the limit at this rate.
#CYCLONEDDS_URI="$CYCLONEDDS_URI,<Int><Test><Xmit>10</>"
#MallocStackLogging=1 ...
$d/ddsperf -L -D$dur -n10 -Qminmatch:2 -Qlivemem:1 $qrss -Qsamples:100000 -Qroundtrips:3000 sub ping & \
    pids[${#pids}]=$!
$d/ddsperf -L -D$dur -n10 -Qminmatch:2 -Qlivemem:3 $qrss pub 100Hz burst 1000 & \
    pids[${#pids}]=$!

sleep $((dur + 1))
#sleep 5
#malloc_history ${pids[0]} -allByCount > xx1.txt
#sleep $((dur - 6))
#malloc_history ${pids[0]} -allByCount > xx2.txt
#sleep 1

for pid in ${pids[@]} ; do
    if kill -0 $pid 2>/dev/null ; then
        echo "killing process $pid"
        kill -9 $pid
        exitcode=2
    fi
    wait $pid
    x=$?
    if [[ $x -gt $exitcode ]] ; then
        exitcode=$x
    fi
done
if [[ $exitcode -gt 0 ]] ; then
    echo "** FAILED **"
else
    echo "** OK **"
fi
exit $exitcode
