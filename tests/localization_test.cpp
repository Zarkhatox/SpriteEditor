#include "../localization.hpp"
#include <cassert>
#include <iostream>

int main() {
    ui::english = true;
    assert(ui::translate(L"Dossier de travail") == L"Working folder");
    assert(ui::translate(L"Renommé : dessin.png") == L"Renamed: dessin.png");
    assert(ui::translate(L"Enregistrer les modifications de « spr_test » ?") == L"Save changes to “spr_test”?");
    assert(ui::translate(L"Un nom créé par l’utilisateur") == L"Un nom créé par l’utilisateur");
    ui::english = false;
    assert(ui::translate(L"Dossier de travail") == L"Dossier de travail");
    assert(ui::translate(L"Renommé : dessin.png") == L"Renommé : dessin.png");
    std::cout << "Language switching and dynamic text passed\n";
}
