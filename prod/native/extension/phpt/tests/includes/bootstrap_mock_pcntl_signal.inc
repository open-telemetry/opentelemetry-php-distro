<?php
declare(strict_types=1);

// The bootstrap runs in RINIT of the distro, after the early RINIT of pcntl. A second RINIT of pcntl would reset its signal table.
require __DIR__ . '/bootstrap_mock.inc';

function phptEarlyRinitSignalHandler(int $signo): void
{
}

pcntl_signal(SIGUSR1, 'phptEarlyRinitSignalHandler');
