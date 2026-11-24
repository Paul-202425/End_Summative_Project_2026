/*
 * program.c - Simple Bank Transaction Processing System
 *
 * Project 1: Investigating and Reverse Engineering an ELF Executable
 *
 * The program manages one bank account. It stores six transactions on the
 * heap, processes them in a loop (deposits are added to the balance,
 * withdrawals are subtracted unless they would overdraw the account), prints
 * the totals and releases the memory.
 *
 * Exactly three user-defined functions exist in addition to main():
 *   1. create_transactions()   allocates the records with calloc() and fills them
 *   2. process_transactions()  loops over the records and applies each one
 *   3. print_summary()         displays total deposits, total withdrawals, balance
 *
 * Release build (analysed with readelf/objdump/strace in Parts B and C):
 *     gcc -Wall -O0 -fno-inline -o program program.c
 *     strip program
 *
 * Debug build (analysed with gdb in Part D):
 *     gcc -Wall -O0 -g -fno-inline -o program_debug program.c
 */

#include <stdio.h>   /* printf, fprintf                              */
#include <stdlib.h>  /* calloc, free, EXIT_SUCCESS, EXIT_FAILURE      */

#define NUM_TRANSACTIONS 6

/*
 * One bank transaction.
 * On x86-64 the compiler inserts 4 bytes of padding after 'id' (so that
 * 'amount' is 8-byte aligned) and 7 bytes after 'type', so
 * sizeof(struct Transaction) is 24 bytes.
 */
struct Transaction {
    int    id;      /* offset  0: transaction ID                     */
    double amount;  /* offset  8: amount in dollars                  */
    char   type;    /* offset 16: 'D' = deposit, 'W' = withdrawal    */
};

/*
 * Global variables. They live for the whole run of the program, outside both
 * the stack and the heap.
 */
double account_balance = 1500.00;  /* initialised global       -> .data */
double total_deposits;             /* zero-initialised global  -> .bss  */
double total_withdrawals;          /* zero-initialised global  -> .bss  */
int    rejected_count;             /* zero-initialised global  -> .bss  */

/*
 * create_transactions - allocate 'count' transactions on the heap and fill
 * them with sample data. Returns NULL if 'count' is invalid or calloc fails.
 */
struct Transaction *create_transactions(int count)
{
    /* Sample input. 'static const' keeps these tables in .rodata. */
    static const double amounts[NUM_TRANSACTIONS] = {
        2500.00, 800.00, 1200.50, 300.25, 5000.00, 750.00
    };
    static const char types[NUM_TRANSACTIONS] = {
        'D', 'W', 'D', 'W', 'W', 'D'
    };
    struct Transaction *list;

    if (count <= 0 || count > NUM_TRANSACTIONS)
        return NULL;

    /* calloc() zero-fills the block, so the padding bytes are 0 as well. */
    list = calloc(count, sizeof(struct Transaction));
    if (list == NULL)
        return NULL;

    for (int i = 0; i < count; i++) {
        list[i].id     = 1001 + i;
        list[i].amount = amounts[i];
        list[i].type   = types[i];
    }
    return list;
}

/*
 * process_transactions - apply every transaction to the account.
 * Deposits are always accepted. A withdrawal is accepted only when the
 * balance covers it; otherwise it is rejected and counted.
 */
void process_transactions(struct Transaction *list, int count)
{
    printf("%-6s %-11s %10s %11s  %s\n", "ID", "Type", "Amount", "Balance", "Status");

    for (int i = 0; i < count; i++) {
        struct Transaction *t = &list[i];

        if (t->type == 'D') {
            account_balance += t->amount;
            total_deposits  += t->amount;
            printf("%-6d %-11s %10.2f %11.2f  %s\n",
                   t->id, "Deposit", t->amount, account_balance, "OK");
        } else if (t->type == 'W') {
            if (t->amount <= account_balance) {
                account_balance   -= t->amount;
                total_withdrawals += t->amount;
                printf("%-6d %-11s %10.2f %11.2f  %s\n",
                       t->id, "Withdrawal", t->amount, account_balance, "OK");
            } else {
                rejected_count++;
                printf("%-6d %-11s %10.2f %11.2f  %s\n",
                       t->id, "Withdrawal", t->amount, account_balance,
                       "REJECTED (insufficient funds)");
            }
        } else {
            printf("%-6d %-11s %10.2f %11.2f  %s\n",
                   t->id, "Unknown", t->amount, account_balance, "SKIPPED");
        }
    }
}

/*
 * print_summary - display the totals that process_transactions() collected
 * in the global variables.
 */
void print_summary(int count)
{
    printf("\n---------------- Summary ----------------\n");
    printf("Transactions processed : %d\n", count);
    printf("Total deposits         : %10.2f\n", total_deposits);
    printf("Total withdrawals      : %10.2f\n", total_withdrawals);
    printf("Rejected withdrawals   : %d\n", rejected_count);
    printf("Final account balance  : %10.2f\n", account_balance);
}

int main(void)
{
    double opening_balance = account_balance;  /* local variable on main's stack frame */
    struct Transaction *transactions;          /* local pointer (stack) to the heap block */

    transactions = create_transactions(NUM_TRANSACTIONS);
    if (transactions == NULL) {
        fprintf(stderr, "Error: could not allocate memory for the transactions\n");
        return EXIT_FAILURE;
    }

    printf("===== Simple Bank Transaction Processor =====\n");
    printf("Opening balance: %.2f\n\n", opening_balance);

    process_transactions(transactions, NUM_TRANSACTIONS);
    print_summary(NUM_TRANSACTIONS);

    free(transactions);   /* release the heap block            */
    transactions = NULL;  /* do not keep a dangling pointer     */
    return EXIT_SUCCESS;
}
