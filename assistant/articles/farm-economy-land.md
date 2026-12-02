id: farm-economy-land
kind: howto
title: Economia, contratos e terras da fazenda | The farm's economy, contracts and land | Economía, contratos y tierras de la granja
keys: dinheiro, money, dinero, preço, price, precio, mercado, market, vender, sell, vender, silo, empréstimo, loan, préstamo, juros, interest, interés, finanças, finances, finanzas, contrato, contract, prazo, deadline, plazo, entregar, deliver, terra, land, tierra, lote, plot, parcela, comprar terra, buy land, divisa, border, linde, get money, add money, get price, sell cargo, take loan, repay loan, get finances, accept contract, get contract, buy land, sell land, is land owned
--- pt
```diagram steps
Colher e carregar | parar no Sell Point: vende pelo preço da estação | aceitar contratos no quadro | comprar terras | as ferramentas trabalham nas terras da fazenda
```
## Economia e mercado (plugin Farm: Economy & Market)
Ponha **Farm Economy** num ator: ele guarda o **Money** da fazenda. A Oficina, os Contratos, as Terras, as Construções e a Loja de Máquinas pagam e recebem por ele. Os preços vêm de `Prices.txt`, por estação (o grão é barato na colheita e caro no inverno). Eles caem enquanto o mercado está cheio do que foi vendido e voltam em Price Recovery dias. Um **Sell Point** (silo, revenda) compra a carga de um veículo parado no seu Range, os montes no chão e os fardos. **Take Loan** empresta até o Loan Limit, com os juros cobrados pelos dias do calendário. **Get Finances** dá a receita, as despesas e o lucro da estação.

## Contratos (plugin Farm: Contracts)
O **Contract Board** mostra as ofertas de `Contracts.txt`: arar, plantar ou colher um **Contract Field**, ou entregar quilos de um material num **Delivery Point**. **Accept Contract** começa o prazo, em dias. Feito a tempo, o pagamento entra no dinheiro (**On Contract Done**). Atrasado, sai uma multa (**On Contract Failed**).

## Terras (plugin Farm: Land Ownership)
Um **Land Plot** é um lote com preço. As divisas aparecem no chão: verdes quando são da fazenda e laranja quando estão à venda. **Buy Land** compra com o dinheiro da fazenda e **Sell Land** vende de volta. Com Work Only Owned, uma ferramenta em terra à venda só puxa, sem trabalhar o solo.
--- en
```diagram steps
Harvest and load | stop at a Sell Point: sold at the season's price | take contracts at the board | buy land | the tools work the farm's land
```
## Economy and market (plugin Farm: Economy & Market)
Put **Farm Economy** on an actor: it holds the farm's **Money**. The Workshop, Contracts, Land, Placeables and the Machine Shop pay and are paid through it. The prices come from `Prices.txt`, by the season (grain is cheap at harvest and dear in winter). They fall while the market is full of what was sold and come back over Price Recovery days. A **Sell Point** (a silo, a dealer) buys the cargo of a vehicle stopped within its Range, the heaps on the ground and the bales. **Take Loan** borrows up to the Loan Limit, with the interest charged by the calendar's days. **Get Finances** gives the season's income, expenses and profit.

## Contracts (plugin Farm: Contracts)
The **Contract Board** shows the offers of `Contracts.txt`: plow, sow or harvest a **Contract Field**, or deliver kilograms of a material at a **Delivery Point**. **Accept Contract** starts its deadline, in days. Done in time, the pay goes into the money (**On Contract Done**). Late, a penalty is taken (**On Contract Failed**).

## Land (plugin Farm: Land Ownership)
A **Land Plot** is a plot with a price. Its borders show on the ground: green when it is the farm's and orange when it is for sale. **Buy Land** buys it with the farm's money and **Sell Land** sells it back. With Work Only Owned, a tool on land for sale only pulls, without working the soil.
--- es
```diagram steps
Cosechar y cargar | parar en un Sell Point: se vende al precio de la estación | aceptar contratos en el tablón | comprar tierras | las herramientas trabajan las tierras de la granja
```
## Economía y mercado (plugin Farm: Economy & Market)
Ponga **Farm Economy** en un actor: guarda el **Money** de la granja. El Taller, los Contratos, las Tierras, las Construcciones y la Tienda de Maquinaria pagan y cobran por él. Los precios vienen de `Prices.txt`, según la estación (el grano es barato en la cosecha y caro en invierno). Bajan mientras el mercado está lleno de lo vendido y se recuperan en Price Recovery días. Un **Sell Point** (silo, comprador) compra la carga de un vehículo parado dentro de su Range, los montones en el suelo y las pacas. **Take Loan** presta hasta el Loan Limit, con el interés cobrado por los días del calendario. **Get Finances** da los ingresos, los gastos y el beneficio de la estación.

## Contratos (plugin Farm: Contracts)
El **Contract Board** muestra las ofertas de `Contracts.txt`: arar, sembrar o cosechar un **Contract Field**, o entregar kilos de un material en un **Delivery Point**. **Accept Contract** empieza su plazo, en días. Hecho a tiempo, el pago entra en el dinero (**On Contract Done**). Con retraso, se cobra una multa (**On Contract Failed**).

## Tierras (plugin Farm: Land Ownership)
Un **Land Plot** es una parcela con precio. Sus lindes se ven en el suelo: verdes cuando es de la granja y naranjas cuando está en venta. **Buy Land** la compra con el dinero de la granja y **Sell Land** la vende de vuelta. Con Work Only Owned, una herramienta en tierra en venta solo tira, sin trabajar el suelo.
