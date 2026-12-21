# Alien Nations 2 Launcher

Nieoficjalny launcher dla **Alien Nations 2 PL** i **The Nations Gold** na Windows. Pozwala uruchomić grę przez DirectX 11 lub natywny Vulkan, wybrać rozdzielczość i powiększyć interfejs misji. Oba renderery działają bez DDrawCompat i DXVK.

| Ustawienia przed startem | Menu F9 w grze |
|:---:|:---:|
| ![Launcher z wybranym Vulkanem, rozdzielczością 2560 × 1440 i skalą HUD 200%](docs/launcher.png) | ![Menu F9 w The Nations Gold przed rozpoczęciem misji](docs/f9.png) |

Ścieżka instalacji na pierwszym zrzucie jest przykładowa. Drugi zrzut przedstawia menu otwarte w Gold.

## Pierwsze uruchomienie

Repozytorium zawiera kod źródłowy. Potrzebujesz własnej instalacji gry i katalogu z prawem zapisu na pliki launchera.

1. Zbuduj projekt zgodnie z instrukcją poniżej.
2. Uruchom **`bin\AN2 Launcher.exe`**. Jeśli instalacji nie ma na liście, kliknij ikonę folderu i wskaż `Bin\Game.exe`.
3. Wybierz renderer, tryb ekranu i rozdzielczość. Na początek warto ustawić rozdzielczość pulpitu, pełny ekran bez ramki i limit 60 FPS.
4. Kliknij **Uruchom grę**. W misji otwórz ustawienia klawiszem **F9**. Esc zamyka menu.

### Obsługiwane wydania

| Gra | Wersja pliku | Wariant |
|---|---|---|
| Alien Nations 2 PL | 1.0.0.25 | Oryginalny polski EXE |
| Alien Nations 2 PL | 1.0.0.25 | Wariant z wcześniejszą modyfikacją okna 1920 × 1080 |
| The Nations Gold | 2.0.0.28 | Wydanie GOG |

Launcher rozpoznaje konkretne pliki po [sumach SHA-256](launcher/GameCopy.cs). Dwa EXE o tym samym numerze wersji mogą mieć inny układ kodu. Przy nieznanej sumie launcher odmawia uruchomienia gry.

### Jak działa kopia gry

Oryginalny `Game.exe` nie wywołuje nowego renderera. Przy pierwszym starcie launcher odczytuje EXE, przygotowuje w pamięci wersję korzystającą z `AN2Display.dll` i sprawdza jej SHA-256. Zapisuje ją w `bin\DX11` lub `bin\Vulkan`. Kolejne uruchomienia wykorzystują tę samą kopię. Jeśli zastany plik różni się od oczekiwanego, launcher pozostawia go bez zmian.

Oryginalny EXE pozostaje nienaruszony. Gra nadal korzysta z danych wybranej instalacji. Ustawienia obrazu i dziennik znajdują się obok lokalnej kopii EXE w plikach `.ini` i `.log`. Profile gry i renderera mają oddzielne ustawienia. Do dystrybucji kodu nie dołączaj wygenerowanych kopii gry.

## Ustawienia

- **Ekran** — okno i pełny ekran bez ramki w obu rendererach. Tryb wyłączny jest dostępny w DX11. Renderer wybierasz przed startem.
- **F9** — wstrzymuje misję, gdy silnik zezwala na pauzę. Zamknięcie ustawień zachowuje wcześniejszą pauzę. Rozdzielczość w trakcie gry można zmieniać dopiero w misji.
- **Interfejs** — skala paneli od 100% do 200% zależnie od dostępnego miejsca. Opcjonalne wygładzanie czcionek powiększonych paneli.
- **Płynność** — limity od 30 do 360 FPS oraz tryb bez limitu. Pulsowanie zaznaczenia ma osobne ustawienie 30 lub 60 kroków na sekundę.
- **Mysz** — ograniczenie kursora do obszaru gry ułatwia przewijanie mapy. Przytrzymaj Alt, aby zwolnić kursor.

## Kompilacja

Na Windows użyj Visual Studio 2022 z narzędziami **Programowanie aplikacji klasycznych w języku C++**, MSVC x86 i Windows SDK. Potrzebne są też CMake 3.21 lub nowszy oraz .NET Framework 4.8 z WPF. Kompilacja Vulkana wymaga dodatkowo Node.js i dostępu do sieci przy pierwszym pobieraniu zależności.

W katalogu repozytorium uruchom poniższe polecenia w PowerShell.

```powershell
.\build.ps1
& '.\bin\AN2 Launcher.exe'
```

Skrypt domyślnie buduje oba renderery. Możesz zbudować jeden poleceniem `.\build.ps1 -Renderer DX11` lub `.\build.ps1 -Renderer Vulkan`. Launcher korzysta z bibliotek znajdujących się w `bin`. Do uruchomienia gotowej aplikacji nie potrzeba Pythona ani Node.js.

Vulkan wymaga 32-bitowego loadera sterownika GPU, Vulkan 1.3, dynamicznego renderowania i `VK_KHR_push_descriptor`. [Konfiguracja CMake](renderer/vulkan/build.cmake) pobiera Vulkan-Headers, volk i glslang w ustalonych wersjach oraz weryfikuje sumy pobranych archiwów.

### Kontrola bez uruchamiania gry

```powershell
& '.\bin\AN2 Launcher.exe' --check | Out-Host
```

Polecenie sprawdza wykryte instalacje, obecność bibliotek rendererów, zgodność kopii EXE i wybór skali HUD przy 800 × 600. Gdy kopii jeszcze nie ma, sprawdza wynik w pamięci. Test wymaga zainstalowanej gry. Nie uruchamia silnika ani nie mierzy wydajności GPU.

Jeżeli start blokuje lokalny `ddraw.dll`, sprawdź katalog `Bin` wybranej gry oraz katalog renderera. Przed zmianą rozdzielczości w misji warto zapisać postęp. W testach zamknięcie okna gry z zewnątrz czasem pozostawiało proces w tle. Do kończenia rozgrywki używaj opcji wyjścia w menu gry.
