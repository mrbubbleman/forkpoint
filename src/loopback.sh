#!/bin/sh
# Two processes, one real UDP conversation, deliberately bad network.
port=${2:-47777}
"$1" host --port "$port" --seconds 8 --lag 50 --loss 5 & host=$!
"$1" join 127.0.0.1:"$port" --seconds 7 --lag 50 --loss 5; join=$?
wait $host; h=$?
[ $h -eq 0 ] && [ $join -eq 0 ]
