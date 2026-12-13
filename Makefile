QCC    = qcc -Vgcc_ntox86_64
CFLAGS = -Wall -Wextra -Werror -O2 -std=gnu11 -Isrc

all: onced act_out oncectl

onced: src/onced.c src/journal.c src/journal.h src/proto.h
	$(QCC) $(CFLAGS) -o $@ src/onced.c src/journal.c

act_out: src/actuator.c src/proto.h
	$(QCC) $(CFLAGS) -o $@ src/actuator.c

oncectl: src/oncectl.c src/proto.h
	$(QCC) $(CFLAGS) -o $@ src/oncectl.c

hosttest: tests/test_journal.c src/journal.c src/journal.h
	gcc -Wall -Wextra -Werror -O2 -std=gnu11 -Isrc -o tests/test_journal tests/test_journal.c src/journal.c
	cd tests && ./test_journal

clean:
	rm -f onced act_out oncectl tests/test_journal tests/test_journal.bin

.PHONY: all hosttest clean
