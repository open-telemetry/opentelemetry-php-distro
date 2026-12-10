<?php

declare(strict_types=1);

// Some work in every request, so that requests overlap in the threads of mpm_event

$sum = 0;
for ($i = 0; $i < 20000; $i++) {
    $sum += strlen(md5((string)$i));
}
echo "ok ", PHP_SAPI, " ZTS=", PHP_ZTS, " ", $sum, "\n";
