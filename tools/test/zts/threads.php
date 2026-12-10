<?php

declare(strict_types=1);

// Runs PHP code in many threads (parallel\Runtime). Every thread goes through GINIT, RINIT, RSHUTDOWN and GSHUTDOWN of the extension.

use parallel\Runtime;

$longLived = (int)(getenv('ZTS_TEST_LONG_LIVED_THREADS') ?: 8);
$shortLivedPerBatch = (int)(getenv('ZTS_TEST_SHORT_LIVED_THREADS_PER_BATCH') ?: 6);
$shortLivedBatches = (int)(getenv('ZTS_TEST_SHORT_LIVED_BATCHES') ?: 10);

$work = function (int $id): int {
    $sum = 0;
    for ($i = 0; $i < 150000; $i++) {
        $sum += strlen(md5((string)($i + $id)));
    }
    file_put_contents('/tmp/thread_' . $id . '_' . getmypid(), (string)$sum);
    return $sum;
};

// phase 1: long lived threads, many tasks each
$runtimes = [];
for ($i = 0; $i < $longLived; $i++) {
    $runtimes[$i] = new Runtime();
}
$futures = [];
for ($round = 0; $round < 10; $round++) {
    foreach ($runtimes as $i => $runtime) {
        $futures[] = $runtime->run($work, [$i]);
    }
}
foreach ($futures as $future) {
    $future?->value();
}
foreach ($runtimes as $runtime) {
    $runtime->close();
}
echo "phase1 ok\n";

// phase 2: short lived threads (create, run, close), several at a time
for ($batch = 0; $batch < $shortLivedBatches; $batch++) {
    $runtimes = [];
    $futures = [];
    for ($i = 0; $i < $shortLivedPerBatch; $i++) {
        $runtimes[$i] = new Runtime();
        $futures[$i] = $runtimes[$i]->run($work, [$i]);
    }
    foreach ($futures as $future) {
        $future?->value();
    }
    foreach ($runtimes as $runtime) {
        $runtime->close();
    }
}
echo "phase2 ok\n";
