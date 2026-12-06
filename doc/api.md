U každého requestu se posílá v body json, se všemi informacemi, a zpět se vrací také json.
Každý typ requestu má vlastní endpoint (na serveru CONFIG\_SV\_SERVER).
Všehcny requesty jsou GET.
S každým requestem se posílá device\_key (CONFIG\_SV\_KEY), což je "zabezpečení".



Typy requestů:

* Nazev tymu - čtečka očekává, že se pošle zpět string s názvem týmu
endpoint: ./team\_info\_name
json co se odesílá: {  
device\_id:      int
device\_key:     string
team\_rfid:      string
}
json co se vraci:   {
team\_name:      string
}



* Penize tymu
endpoint: ./team\_info\_balance
json co se odesílá: {  
device\_id:      int
device\_key:     string
team\_rfid:      string
}
json co se vraci:   {
team\_balance:   int
}



* Tym kupuje ulohy
endpoint ./team\_action\_buy
json co se odesílá: {  
device\_id:      int
device\_key:     string
team\_rfid:      string
ulohy\_A:        int        // ulohy\_a pro počet koupenych uloh typu A, atd...
ulohy\_B:	   int

&#x20;  ulohy\_C:	   int

&#x20;  }
   json co se vraci:   {
   success:        bool	      // asi nejdulezitejsi je vrátit false pokud nemá tym dost penez
   }



* Vratit posledni akci
endpoint ./team\_action\_return\_last
json co se odesílá: {  
device\_id:      int
device\_key:     string
}
json co se vraci:   {
success:        bool
}

