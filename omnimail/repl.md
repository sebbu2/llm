omnimail (disconnected:INBOX)> sieve create newsletters
Create mode [guided/raw] (guided): guided
Match type [header/address] (header): header
Header / Address part (Subject): List-Id
Comparator [contains/is] (contains): contains
Match pattern: digest
Action [fileinto/redirect/addflag/removeflag/discard/keep] (fileinto): fileinto
Action target (folder, email, or flag): Newsletters
Set as active rule? [Y/n]: y
Saved Sieve rule 'newsletters' (active).

omnimail (disconnected:INBOX)> sieve list
  - newsletters [ACTIVE]: if header :contains "List-Id" "digest" {

omnimail (disconnected:INBOX)> sieve modify newsletters
New rule name (leave blank to keep):
...
Updated Sieve rule 'newsletters'.

omnimail (disconnected:INBOX)> sieve delete newsletters
Delete Sieve rule 'newsletters'? [y/N]: y
Deleted Sieve rule 'newsletters'.
: