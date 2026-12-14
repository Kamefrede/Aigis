Real receipts of an archived game run (never regenerated): the 108 p3.receipt v1 documents of the stage-0b join run
<evidence>/modproof-0b/receipts (commit e9784f7be vs control 5902a792f, fixture 0dc7410d75be).
0b-e9784f7.sha256 pins their bytes. tools/p3/tests/modproof_host.sh decodes every one through the C codec on each target and through
modwire.py (decode + re-encode byte for byte). Receipts of later runs are added in their own directory, never by editing these.
