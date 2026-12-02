U každého requestu se posílá v body json, se všemi informacemi, a zpět se vrací také json.
Každý typ requestu má vlastní endpoint (na serveru CONFIG_SV_SERVER).
Všehcny requesty jsou GET.
S každým requestem se posílá device_key (CONFIG_SV_KEY), což je "zabezpečení".


Typy requestů:

 - Nazev tymu - čtečka očekává, že se pošle zpět string s názvem týmu
    endpoint: ./team_info_name
    json co se odesílá: {   
                            device_id:      int
                            device_key:     string
                            team_rfid:      string
                        }
    json co se vraci:   {
                            team_name:      string
                        }



 - Penize tymu
    endpoint: ./team_info_balance
    json co se odesílá: {   
                            device_id:      int
                            device_key:     string
                            team_rfid:      string
                        }
    json co se vraci:   {
                            team_balance:   int
                        }


 - Tym kupuje ulohu
    endpoint ./team_action_buy
    json co se odesílá: {   
                            device_id:      int
                            device_key:     string
                            team_rfid:      string
                            uloha:          char        // 'A' pro ulohu A, atd..
                        }
    json co se vraci:   {
                            success:        bool
                        }


 - Vratit posledni akci
    endpoint ./team_action_return_last
    json co se odesílá: {   
                            device_id:      int
                            device_key:     string
                        }
    json co se vraci:   {
                            success:        bool
                        }
